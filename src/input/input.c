#include "usb_joy.h"
#include "main.h"
#include "ui/dialog.h"
#include "input/ps2kbd.h"
#include "input/usb_hid_keys.h"
#include "apps/app_core.h"
#include "fpga/core_list.h"
#include "apps/app_file_loader.h"
#include "diag/hang_diag.h"

#include <FreeRTOS.h>
#include <task.h>

// Input routing: on-board buttons, joysticks, usb/ps2 events from core1, global hotkeys.
//
// The INPUT task (core0, above APP) forwards usb/ps2/joystick events to the fpga as soon as they
// arrive, so they are not held back while APP is busy (OSD drawing, I2C, SD). Everything that needs the UI (hotkeys, OSD
// navigation) is handed to APP, which runs on_keyboard(). For a hotkey INPUT waits until APP has
// handled it before forwarding further keys, so e.g. Menu+Esc still opens the OSD without the
// Esc reaching the core.

volatile uint16_t joyL;
volatile uint16_t joyR;
static bool prev_kb_repeat_state = false;

enum {
  HOTKEY_NONE = -1,
  HOTKEY_OSD_TOGGLE = -2,
  HOTKEY_REBOOT = -3,
  // >= 0: index of the core OSD item with this hotkey
};

// which global hotkey (if any) the keyboard report / joysticks match
static int hotkey_find(const hid_keyboard_report_t *kbd, uint16_t jl, uint16_t jr) {
  // menu+esc (joy start+c, start+select) to toggle osd only for osd supported cores
  if (core.type != CORE_TYPE_BOOT && core.type != CORE_TYPE_HIDDEN &&
      ((((kbd->modifier & KEY_MOD_LMETA) || (kbd->modifier & KEY_MOD_RMETA)) && kbd->keycode[0] == KEY_ESC) ||
       ((jl & SC_BTN_START) && (jl & UI_JOY_ESC)) ||
       ((jr & SC_BTN_START) && (jr & UI_JOY_ESC))
      )
    ) {
    return HOTKEY_OSD_TOGGLE;
  }

  // ctrl+alt+backspace (joy start+x): back to the boot core (back_to_menu())
  if (
      (((kbd->modifier & KEY_MOD_LCTRL) || (kbd->modifier & KEY_MOD_RCTRL)) &&
      ((kbd->modifier & KEY_MOD_LALT) || (kbd->modifier & KEY_MOD_RALT)) &&
        kbd->keycode[0] == KEY_BACKSPACE) ||
        (((jl & SC_BTN_START) && (jl & SC_BTN_X))) ||
        (((jr & SC_BTN_START) && (jr & SC_BTN_X)))
        ) {
    return HOTKEY_REBOOT;
  }

  // osd hotkey
  for (uint8_t i=0; i<core.osd_len; i++) {
    // modifier matches (or the hotkey has no modifier)
    if ((core.osd[i].keys[0] != 0 && (kbd->modifier & core.osd[i].keys[0])) || (core.osd[i].keys[0] == 0)) {
      if (core.osd[i].keys[1] != 0 && (kbd->keycode[0] == core.osd[i].keys[1])) {
        return i;
      }
    }
  }
  return HOTKEY_NONE;
}

// the backup RAM first, then the log (the result of the flush) gets to the port before the reboot
void flush_and_reboot() {
  bk_flush();
  core_eeprom_flush();
  sd1_sync_before_reboot();
  d_flush();
  ms_delay(100);
  chip_reboot();
}

// the menu hotkey went off and its keys are still down: a held combo does not go off again in the
// boot core (the key repeat, a pad event); cleared by input_tick_ui() when the keys are let go
static bool menu_held = false;

// back to the boot core (Ctrl+Alt+Backspace, joy Start+X, the menu button action). From a core the
// boot core is loaded in place, without an MCU reboot: the USB host keeps running and the devices
// behind a hub are not reset (some did not come back after the reboot). In the boot core the MCU
// reboots as before, the way out of a stuck state.
static void back_to_menu(void) {
  menu_held = true;
  if (core.type == CORE_TYPE_BOOT) flush_and_reboot();
  else core_list_return();
}

// the osd of a core with one (Menu+Esc, the osd button action)
static void osd_toggle() {
  if (core.type == CORE_TYPE_BOOT || core.type == CORE_TYPE_HIDDEN) return;
  if (!is_osd) {
    // a file loader core opens on its files, also when it was left in its menu (Options)
    if (core.type == CORE_TYPE_FILELOADER && osd_state == state_main) osd_state = state_file_loader;
    is_osd = true;
    ui_osd_opened();
    osd_show_menu();
  } else {
    ui_osd_hide();
  }
}

static void btn_run(uint8_t i, uint8_t action) {
  d_printf("Button %u: action %u", i+1, action); d_println();
  switch (action) {
    case BTN_ACTION_OSD:
      osd_toggle();
      break;
    case BTN_ACTION_MENU:
      back_to_menu();
      break;
    case BTN_ACTION_RELOAD:
      do_reload();
      break;
    case BTN_ACTION_BOOTSEL:
      bk_flush();
      core_eeprom_flush();
      sd1_sync_before_reboot();
      hang_diag_stop();
      matrix_icon(MATRIX_ICON_BOOTSEL); // the bootloader leaves the matrix as it is
      dialog_notice("Firmware update", "Do not power off the board");
      ms_delay(100);
      chip_reboot_bootsel();
      break;
    case BTN_ACTION_MSC:
    case BTN_ACTION_MSC2:
      hang_diag_stop();
      msc_reboot_to_msc(action == BTN_ACTION_MSC2 ? 2 : 1); // flushes the backup RAM
      break;
  }
}

#define BTN_DEBOUNCE_MS 20

// the on-board buttons by the actions of the core (core.btn, make_core "buttons"):
// press "core" sends the press and the release to the core at once, and its hold runs while the
// button is still held; another press action runs on the press when the button has no hold, else
// on a release before the hold time (a hold runs only the hold action)
void input_tick_buttons() {
  static bool state[CORE_BUTTONS];
  static bool held[CORE_BUTTONS];   // the hold action ran: the release does nothing
  static uint32_t debounce[CORE_BUTTONS] = {}, pressed_for[CORE_BUTTONS] = {};

  for (uint8_t i=0; i<CORE_BUTTONS; i++) {
    const core_btn_t *b = &core.btn[i];
    bool pressed = btn_read(i);
    if (pressed == state[i]) {
      debounce[i] = ms_now();
      if (pressed && b->hold != BTN_ACTION_NONE && !held[i] && ms_since(pressed_for[i]) >= b->hold_ms) {
        held[i] = true;
        btn_run(i, b->hold);
      }
      continue;
    }
    if (ms_since(debounce[i]) < BTN_DEBOUNCE_MS) continue;

    state[i] = pressed;
    d_printf("Button %u: %s", i+1, pressed ? "on" : "off"); d_println();
    if (pressed) {
      held[i] = false;
      pressed_for[i] = ms_now();
    }
    if (b->press == BTN_ACTION_CORE) {
      link_sys_btn(i, pressed);
    } else if (pressed ? b->hold == BTN_ACTION_NONE : (b->hold != BTN_ACTION_NONE && !held[i])) {
      btn_run(i, b->press);
    }
  }
}

// read on-board joysticks and merge the usb ones; true if a side changed
static void joy_poll(bool *changedL, bool *changedR) {
  static uint16_t prevJoyL = 0;
  static uint16_t prevJoyR = 0;
  uint16_t l, r;
  board_joy_read(&l, &r);

  // merge the usb pads (HID and XInput share the two ports)
  uint16_t usb[2];
  usb_joy_snapshot(usb);
  l |= usb[0];
  r |= usb[1];

  joyL = l;
  joyR = r;

  (*changedL) = (l != prevJoyL);
  (*changedR) = (r != prevJoyR);
  prevJoyL = l;
  prevJoyR = r;
  if ((*changedL)) { d_printf("SEGA L: %u", l); d_println(); }
  if ((*changedR)) { d_printf("SEGA R: %u", r); d_println(); }
}

static void joy_send(bool changedL, bool changedR) {
  uint16_t l = joyL, r = joyR;
  if (changedL) link_hid_joy(0, l);
  if (changedR) link_hid_joy(1, r);
}

// forward one event from core1 to the fpga (keys, joysticks and the mouse are not forwarded while
// the OSD is open)
static void event_forward(const link_event_t *ev) {
  switch (ev->kind) {
    case LINK_EV_KBD:
    case LINK_EV_PS2:
    case LINK_EV_MOUSE:
      if (!is_osd) {
        link_hid_forward(ev);
      }
      break;
    default:
      link_hid_forward(ev);
  }
}

#define JOY_REPEAT_DELAY_MS 500
#define JOY_REPEAT_MS 100
#define JOY_DIRS (SC_BTN_UP | SC_BTN_DOWN | SC_BTN_LEFT | SC_BTN_RIGHT)

// use repeat state to fire on_keyboard event for osd repeating navigation
void input_tick_repeat() {
  if (is_osd && kb_repeat_key && kb_repeat_state && !prev_kb_repeat_state) {
    ui_repeat = true;
    on_keyboard();
    ui_repeat = false;
  }
  prev_kb_repeat_state = kb_repeat_state;

  // a held joystick direction repeats in the OSD like a held key
  static uint16_t joy_held = 0;
  static bool joy_repeating = false;
  static uint32_t joy_timer = 0;
  uint16_t dirs = is_osd && ui_joy_repeats() ? (joyL | joyR) & JOY_DIRS : 0;
  if (dirs != joy_held) {
    joy_held = dirs;
    joy_repeating = false;
    joy_timer = ms_now();
  } else if (dirs && ms_since(joy_timer) >= (joy_repeating ? JOY_REPEAT_MS : JOY_REPEAT_DELAY_MS)) {
    joy_repeating = true;
    joy_timer = ms_now();
    ui_repeat = true;
    on_keyboard();
    ui_repeat = false;
  }
}


static TaskHandle_t input_task_handle = NULL;
static volatile uint32_t ui_posted = 0;   // events handed to APP (written by INPUT)
static volatile uint32_t ui_done = 0;     // events handled by APP (written by APP)
static volatile bool input_waiting = false;

#define INPUT_TASK_STACK 1024 // words
#define INPUT_TASK_PRIORITY (configMAX_PRIORITIES / 2 + 1) // above APP
#define INPUT_ACK_TIMEOUT_MS 500

// hand an event to APP (it runs on_keyboard()); optionally wait until APP has handled it
static void post_to_app(bool wait) {
  uint32_t target = ++ui_posted;
  if (!wait) return;
  input_waiting = true;
  TickType_t start = xTaskGetTickCount();
  while ((int32_t)(target - ui_done) > 0 && (xTaskGetTickCount() - start) < pdMS_TO_TICKS(INPUT_ACK_TIMEOUT_MS)) {
    ulTaskNotifyTake(pdTRUE, 1);
  }
  input_waiting = false;
}

// the keys of this report make a Menu+key hotkey of the core (called from both MCU cores: the table
// of hotkeys only changes while a core is loaded)
bool input_is_menu_hotkey(const hid_keyboard_report_t *kbd) {
  if (!kbd->keycode[0] || !(kbd->modifier & (KEY_MOD_LMETA | KEY_MOD_RMETA))) return false;
  for (uint8_t i=0; i<core.osd_len; i++) {
    if ((core.osd[i].keys[0] & (KEY_MOD_LMETA | KEY_MOD_RMETA)) && (kbd->modifier & core.osd[i].keys[0]) &&
        core.osd[i].keys[1] == kbd->keycode[0]) {
      return true;
    }
  }
  return false;
}

static void input_route(const link_event_t *packet) {
  // the key of a Menu+key hotkey of the core: the machine in the core does not get it (here the USB
  // report; the PS/2 stream of the same keys in hid_app.c). It stays hidden
  // until the key is released, also when Menu is released first (the report is sent again then, with
  // the key and without the modifier). Hotkeys without Menu (F12, Ctrl+Alt+Del) still reach the core.
  static uint8_t hidden_key = 0;
  if (packet->kind == LINK_EV_KBD && packet->idx == 1) {
    if (packet->val != hidden_key) hidden_key = 0;
    if (packet->val != 0) {
      // key press: APP runs on_keyboard(); for a hotkey wait for it, since it may open the OSD
      hid_keyboard_report_t kbd;
      hid_kbd_report_get(&kbd);
      int hotkey = is_osd ? HOTKEY_NONE : hotkey_find(&kbd, joyL, joyR);
      post_to_app(hotkey != HOTKEY_NONE);
      if (input_is_menu_hotkey(&kbd)) hidden_key = packet->val;
    }
    if (hidden_key) {
      link_event_t none = *packet;
      none.val = 0;
      event_forward(&none);
      return;
    }
  }
  event_forward(packet);
}

static void input_task(void *param) {
  for (;;) {
    // woken by link_hid_queue, or every tick to poll the joysticks
    ulTaskNotifyTake(pdTRUE, 1);
    if (msc_active()) {
      // no core is loaded in msc mode
      link_event_t ev;
      while (link_hid_queue_pop(&ev)) {}
      continue;
    }

    bool changedL, changedR;
    joy_poll(&changedL, &changedR);
    if (changedL) post_to_app(false);
    if (changedR) post_to_app(false);
    joy_send(changedL, changedR);

    link_event_t ev;
    while (link_hid_queue_pop(&ev)) {
      input_route(&ev);
    }
  }
}

void input_task_start() {
  if (xTaskCreateAffinitySet(input_task, "INPUT", INPUT_TASK_STACK, NULL, INPUT_TASK_PRIORITY, 1 << 0, &input_task_handle) != pdPASS) {
    panic("Unable to create INPUT task");
  }
  link_set_event_task(input_task_handle);
}

// APP side: run on_keyboard() for the events INPUT handed over, keep the keyboard led
void input_tick_ui() {
  if (ui_done != ui_posted) {
    // the events share the current reports (keyboard, pads), they are no snapshots: a second
    // on_keyboard() saw the same keys again, so a switch hotkey turned twice (back to where it
    // was) when two events waited while APP drew. Handle them once; later ones come next turn.
    uint32_t target = ui_posted;
    on_keyboard();
    ui_done = target;
  }
  if (input_waiting && input_task_handle) {
    xTaskNotifyGive(input_task_handle);
  }

  static bool prev_kbd_led = false;
  hid_kbd_report_sync();
  if (menu_held && hotkey_find(&usb_keyboard_report, joyL, joyR) != HOTKEY_REBOOT) menu_held = false;
  bool kbd_led = usb_keyboard_report.modifier != 0 || usb_keyboard_report.keycode[0] != 0;
  if (kbd_led != prev_kbd_led) {
    prev_kbd_led = kbd_led;
    led_write(1, kbd_led);
  }
}


// the popup of a switch changed by a hotkey
static void hotkey_popup(uint8_t i) {
  dialog_toast(core.osd[i].name, core.osd[i].options[core.osd[i].val].name, i);
}

// the event was the menu hotkey: the screen it opened does not get its keys
static bool menu_event = false;

bool on_global_hotkeys() {

  bool joy = ui_joy_hotkeys();
  int hotkey = hotkey_find(&usb_keyboard_report, joy ? joyL : 0, joy ? joyR : 0);

  if (hotkey == HOTKEY_OSD_TOGGLE) {
    osd_toggle();
    return true;
  }

  if (hotkey == HOTKEY_REBOOT) {
    menu_event = true;
    if (!menu_held) back_to_menu();
    return true;
  }

  if (hotkey >= 0) {
    uint8_t i = hotkey;
    if (core.osd[i].type == CORE_OSD_TYPE_SWITCH || core.osd[i].type == CORE_OSD_TYPE_NSWITCH) {
      if (core.osd[i].options_len > 0) {
        curr_osd_item = i;
        core_osd_change(i, 1);
        if (!is_osd) hotkey_popup(i);
      }
    } else if (core.osd[i].type == CORE_OSD_TYPE_RADIO) {
      curr_osd_item = i;
      core_osd_change(i, 1);
      if (!is_osd) hotkey_popup(core.osd[i].radio_item);
    } else if (core.osd[i].type == CORE_OSD_TYPE_TRIGGER) {
        core_trigger(i);
    } else if (core_osd_is_file(i)) {
      // a file loader core: its menu (Options) shows the item
      if (osd_state == state_file_loader) {
        app_file_loader_leave();
        osd_state = state_main;
      }
      is_osd = true;
      curr_osd_item = i;
      osd_show_menu();
    }
    // kgo2: only marks the settings as changed, so a hotkey is saved without waiting for the next key
    if (core.osd_need_save && core.format != CORE_FORMAT_KGO1) app_core_save(curr_osd_item);
    return true;
  }

  if (core.osd_need_save) {
    app_core_save(curr_osd_item);
  }

  return false;
}

void on_keyboard() {

  hid_kbd_report_sync();

  menu_event = false;
  need_redraw = on_global_hotkeys();
  if (menu_event) return;

  // in-osd keyboard handle
  ui_on_keyboard();
}
