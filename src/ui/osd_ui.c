#include "main.h"
#include "ui/osd2.h"
#include "ui/ui2.h"
#include "input/ps2kbd.h"
#include "input/usb_hid_keys.h"
#include "apps/app_core.h"
#include "apps/app_boot.h"
#include "apps/app_file_loader.h"
#include "apps/app_setup.h"
#include "apps/app_about.h"
#include "apps/app_pad_mapper.h"
#include "apps/app_rtc.h"
#include "apps/app_msc.h"
#include "masked_input.h"
#include "kg_list.h"

// OSD state and the app screens (one per osd_state)

volatile bool is_osd = false;       // also read by the input task
static bool is_osd_hiding = false;
bool need_redraw = false;
static uint32_t hide_timer = 0;
uint8_t osd_state;
uint8_t osd_return_state;
bool ui_repeat = false;

static bool is_popup_hiding = false;
static uint32_t popup_timer = 0;
static uint8_t osd_prev_state = state_main;

typedef struct {
  void (*overlay)();
  void (*on_keyboard)();
  void (*tick)(); // optional, every loop while the app owns the OSD
} app_t;

static void app_core_show() { app_core_overlay(true); }
static void app_file_loader_show() { app_file_loader_overlay(false); }

// indexed by osd_state_e
static const app_t apps[] = {
  { app_core_show,                                     app_core_on_keyboard },         // state_main
  { app_setup_overlay,                                 app_setup_on_keyboard },        // state_setup
  { app_about_overlay,                                 app_about_on_keyboard },        // state_about
  { app_boot_overlay,                                  app_boot_on_keyboard },         // state_core_browser: the boot core
  { app_file_loader_show,                              app_file_loader_on_keyboard },  // state_file_loader
  { app_pad_mapper_overlay,                            app_pad_mapper_on_keyboard,     app_pad_mapper_tick }, // state_pad_mapper
  { app_rtc_overlay,                                   app_rtc_on_keyboard,            app_rtc_tick }, // state_rtc
  { app_boot_overlay,                                  app_boot_on_keyboard },         // state_wifi: gone (Ф4), kept for the AT names
  { app_boot_overlay,                                  app_boot_on_keyboard },         // state_settings: gone
  { app_boot_overlay,                                  app_boot_on_keyboard },         // state_ft_setup: gone
  { app_msc_overlay,                                   app_msc_on_keyboard },          // state_msc
};
static const uint8_t apps_len = sizeof(apps) / sizeof(apps[0]);

void osd_handle(bool force) {
  if (is_osd || force) {
    if ((osd_prev_state != osd_state) || force) {
      osd_prev_state = osd_state;
      if (osd_state < apps_len) {
        apps[osd_state].overlay();
      }
    }
  }
}

// Esc on the root of the OSD: only a new press closes it. An event is the reports as they are,
// so an Esc still held from Menu+Esc, or after Esc on a sub-page, would close it too. INPUT posts
// only the presses of the keyboard, not the releases: ui_tick() sees Esc let go.
static bool esc_held = false; // Esc (keyboard or pad) is down and was seen by an event
static bool esc_new = false;  // the event is the first one of this Esc press

void ui_on_keyboard() {
  bool esc = ui_nav_key() == KEY_ESC;
  esc_new = esc && !esc_held && !ui_repeat;
  if (esc) esc_held = true;
  if (is_osd && osd_state < apps_len) {
    apps[osd_state].on_keyboard();
  }
}

void ui_osd_opened() {
  esc_held = true;
}

bool ui_root_esc(uint8_t key) {
  return key == KEY_ESC && esc_new && core.type != CORE_TYPE_BOOT && core.type != CORE_TYPE_HIDDEN;
}

// the popup on screen is hidden after 500 ms
void ui_popup_start(void) {
  is_popup_hiding = true;
  popup_timer = ms_now();
}

void ui_osd_hide() {
  if (is_osd_hiding) return;
  is_osd_hiding = true;
  hide_timer = ms_now();
  osd2_show(false);
}

// another core is loaded in place (core_list_return()): a hide or a popup timer of the core
// before does not go off on the screen of the new one
void ui_osd_reset_timers() {
  is_osd_hiding = false;
  is_popup_hiding = false;
}

void ui_tick() {
  if (esc_held && ui_nav_key() != KEY_ESC) esc_held = false;

  if (is_osd && osd_state < apps_len && apps[osd_state].tick) {
    apps[osd_state].tick();
  }

  // set is_osd off after 200ms of real switching off 
  // to avoid esc keypress passes to the host
  if (is_osd_hiding && ms_since(hide_timer) >= 200) {
    is_osd = false;
    is_osd_hiding = false;
  }

  // hide popup after 500 ms
  if (is_popup_hiding && ms_since(popup_timer) >= 500) {
    is_popup_hiding = false;
    osd2_popup(0, 0, 0, 0, 0, false);
    osd_handle(true); // reinit osd
  }
}

void on_time() {
  if (osd2_active() && is_osd) ui2_clock(); // the header of the screens
}

static bool in_report(const hid_keyboard_report_t *r, uint8_t key) {
  for (uint8_t i = 0; i < 6; i++) if (r->keycode[i] == key) return true;
  return false;
}

uint8_t ui_pressed_keys(hid_keyboard_report_t *prev, uint8_t *keys) {
  const hid_keyboard_report_t *r = &usb_keyboard_report;
  uint8_t n = 0;
  for (uint8_t i = 0; i < 6; i++) {
    if (r->keycode[i] && !in_report(prev, r->keycode[i])) keys[n++] = r->keycode[i];
  }
  if (n == 0 && memcmp(r, prev, sizeof(*r)) == 0 && kb_repeat_key && in_report(r, kb_repeat_key)) {
    keys[n++] = kb_repeat_key;
  }
  *prev = (*r);
  return n;
}

uint8_t ui_joy_key() {
  uint16_t joy = joyL | joyR;
  return (joy & SC_BTN_UP) ? KEY_UP : (joy & SC_BTN_DOWN) ? KEY_DOWN :
         (joy & SC_BTN_LEFT) ? KEY_LEFT : (joy & SC_BTN_RIGHT) ? KEY_RIGHT :
         (joy & (SC_BTN_A | SC_BTN_B)) ? KEY_ENTER : (joy & UI_JOY_ESC) ? KEY_ESC : 0;
}

uint8_t ui_nav_key() {
  uint8_t key = usb_keyboard_report.keycode[0];
  if (key == KEY_KPENTER) return KEY_ENTER;
  return key ? key : ui_joy_key();
}

bool ui_list_key(uint16_t *sel, uint16_t len, uint16_t page, uint8_t key) {
  switch (key) {
    case KEY_UP:    kg_list_move(sel, len, page, KG_LIST_UP); return true;
    case KEY_DOWN:  kg_list_move(sel, len, page, KG_LIST_DOWN); return true;
    case KEY_LEFT:  kg_list_move(sel, len, page, KG_LIST_PAGE_UP); return true;
    case KEY_RIGHT: kg_list_move(sel, len, page, KG_LIST_PAGE_DOWN); return true;
  }
  return false;
}

bool ui_joy_edit(char *text, size_t max, uint8_t key) {
  size_t len = strlen(text);
  if (key == KEY_UP || key == KEY_DOWN) kg_text_turn(text, max, key == KEY_UP ? 1 : -1);
  else if (key == KEY_RIGHT) kg_text_add(text, max);
  else if (key == KEY_LEFT) { if (len > 0) text[len - 1] = '\0'; }
  else return false;
  return true;
}

bool ui_joy_repeats() {
  if (osd_state == state_pad_mapper) return app_pad_mapper_listing();
  return true;
}

bool ui_joy_hotkeys() {
  return !is_osd || ui_joy_repeats();
}
