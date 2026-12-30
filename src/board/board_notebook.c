#include "config.h"

#if HW_ID == HW_ID_NOTEBOOK

// The Karabas Notebook (karabas-notebook-pcb + the module karabas-sodimm-pcb): what it has on top of
// the Mini G (board_mini.c): the I/O expander with the volume, brightness and power buttons, the
// amplifiers, the backlight and the supply of the panel, the battery monitor.
//
// The NOTEBOOK task polls the expander every 20 ms (its interrupt is not wired; the pulse of the power
// button can be 32 ms short) and does all the I2C of these chips. What needs the OSD, the card or the
// EEPROM is left to APP: board_notebook_tick().

#include "main.h"
#include "board.h"
#include "eeprom24.h"
#include "ina226.h"
#include "mcp4725.h"
#include "nb_levels.h"
#include "tca9535.h"
#include "tpa_amps.h"
#include "ui/dialog.h"

#include <FreeRTOS.h>
#include <task.h>

// the pins of the expander: P00..P07, P10..P17
#define X_SPK_EN     (1u << 0)
#define X_PANEL_EN   (1u << 1)
#define X_BL_EN      (1u << 2)
#define X_USB_PWR_EN (1u << 3)
#define X_USB_FAULT  (1u << 4)  // low: overload
#define X_PWR_KILL   (1u << 5)  // low: power off; an input otherwise
#define X_PWR_INT    (1u << 6)  // low: the power button
#define X_CHG        (1u << 7)  // low: charging (only with the adapter)
#define X_BTN_VOL_DN (1u << 8)
#define X_BTN_VOL_UP (1u << 9)
#define X_BTN_BRI_DN (1u << 10)
#define X_BTN_BRI_UP (1u << 11)
#define X_HP_DET     (1u << 12) // high: headphones in; it mutes the speakers in hardware too
#define X_PD_OK      (1u << 15) // low: the adapter gives 15 V

#define X_OUTPUTS (X_SPK_EN | X_PANEL_EN | X_BL_EN | X_USB_PWR_EN)

#define NOTEBOOK_TASK_STACK 1024 // words
#define NOTEBOOK_TASK_PRIORITY (configMAX_PRIORITIES / 2 + 1) // above APP, as MATRIX
#define POLL_MS 20
#define HP_POLLS 5          // 100 ms
#define SAVE_MS 2000        // the levels are saved this long after the last step
#define BL_ON_MS 250        // the backlight after the start of the picture (the panel: 200 or more)
#define BL_OFF_MS 200       // the picture goes on after the backlight went off
#define PANEL_OFF_MS 500    // the panel stays off at least this long
#define POWER_APP_MS 5000   // APP did not take the power button: off without it
#define POWER_DEAD_MS 2000  // still alive after PWR_KILL

#define EEPROM_LEVELS (EEPROM24_FW_BASE + 0xC0) // 0x7FC0, the last page, in the area of the firmware
_Static_assert(MAX_EEPROM_BANKS == EEPROM24_CORE_BANKS, "the EEPROM banks of the cores");
_Static_assert(EEPROM_LEVELS >= EEPROM24_FW_BASE && EEPROM_LEVELS + NB_RECORD_SIZE <= EEPROM24_SIZE, "the levels are in the area of the firmware");
_Static_assert(EEPROM24_CORE_SIZE <= EEPROM24_FW_BASE, "the cores do not reach the area of the firmware");

static bool has_expander = false;
static uint16_t out;              // the output latch; with the I2C lock
static nb_levels_t levels;        // written by the task
static volatile bool hp_in = false;

// from the task to APP
enum { TOAST_NONE, TOAST_SPK, TOAST_HP, TOAST_BRI };
static volatile uint8_t toast = TOAST_NONE;
static volatile bool save_wanted = false;
static volatile uint32_t changed_at;
static volatile bool power_pressed = false;
static volatile bool power_taken = false;

// the panel, from APP to the task
static volatile bool panel_on = false;
static volatile uint32_t panel_on_at, panel_off_at;

// ---- the expander ----

static bool out_set(uint16_t mask, bool on) {
  i2c_bus_lock();
  uint16_t v = on ? out | mask : out & ~mask;
  bool ok = v == out || tca9535_write(v);
  if (ok) out = v;
  i2c_bus_unlock();
  return ok;
}

static bool x_read(uint16_t *in) {
  i2c_bus_lock();
  bool ok = tca9535_read(in);
  i2c_bus_unlock();
  return ok;
}

// PWR_KILL low: the power controller cuts the supply. Only comes back when it did not
static void power_kill(void) {
  i2c_bus_lock();
  out &= ~(X_PWR_KILL | X_BL_EN | X_PANEL_EN | X_SPK_EN);
  tca9535_write(out);
  tca9535_direction(X_OUTPUTS | X_PWR_KILL);
  i2c_bus_unlock();
  ms_delay(POWER_DEAD_MS);
  i2c_bus_lock();
  out |= X_PWR_KILL;
  tca9535_write(out);
  tca9535_direction(X_OUTPUTS);
  i2c_bus_unlock();
}

// ---- the task ----

static void speakers_apply(bool hp) {
  // the headphones: the hardware holds the amplifier in shutdown, where it forgets its registers
  if (hp) { out_set(X_SPK_EN, false); return; }
  out_set(X_SPK_EN, true);
  for (uint8_t i = 0; i < 10; i++) { // it answers a moment after its start
    i2c_bus_lock();
    bool ok = tpa2016_set(levels.spk > 0, nb_spk_gain_reg(levels.spk));
    i2c_bus_unlock();
    if (ok) return;
    vTaskDelay(1);
  }
  d_println("Notebook: the speaker amplifier does not answer");
}

static void headphones_apply(bool hp) {
  i2c_bus_lock();
  bool ok = tpa6130_set(hp && levels.hp > 0, nb_hp_reg(levels.hp));
  i2c_bus_unlock();
  if (!ok) d_println("Notebook: the headphone amplifier does not answer");
}

static void brightness_apply(void) {
  i2c_bus_lock();
  bool ok = mcp4725_write(nb_dac_code(levels.bri));
  i2c_bus_unlock();
  if (!ok) d_println("Notebook: the brightness DAC does not answer");
}

static void level_changed(uint8_t kind) {
  toast = kind;
  changed_at = ms_now();
  save_wanted = true;
}

static void volume_step(int d) {
  bool hp = hp_in;
  nb_level_step(hp ? &levels.hp : &levels.spk, d, 0, NB_VOL_MAX);
  if (hp) headphones_apply(true); else speakers_apply(false);
  level_changed(hp ? TOAST_HP : TOAST_SPK); // at the end of the range too: the level is shown
}

static void brightness_step(int d) {
  nb_level_step(&levels.bri, d, NB_BRI_MIN, NB_BRI_MAX);
  brightness_apply();
  level_changed(TOAST_BRI);
}

static void poll_buttons(uint16_t in) {
  static nb_button_t vol_dn, vol_up, bri_dn, bri_up;
  if (nb_button_poll(&vol_dn, !(in & X_BTN_VOL_DN))) volume_step(-1);
  if (nb_button_poll(&vol_up, !(in & X_BTN_VOL_UP))) volume_step(1);
  if (nb_button_poll(&bri_dn, !(in & X_BTN_BRI_DN))) brightness_step(-1);
  if (nb_button_poll(&bri_up, !(in & X_BTN_BRI_UP))) brightness_step(1);
}

static void poll_headphones(uint16_t in) {
  static uint8_t polls = 0;
  bool hp = (in & X_HP_DET) != 0;
  if (hp == hp_in) { polls = 0; return; }
  if (++polls < HP_POLLS) return;
  polls = 0;
  hp_in = hp;
  headphones_apply(hp);
  speakers_apply(hp);
  d_println(hp ? "Headphones in" : "Headphones out");
}

static void poll_power(uint16_t in) {
  static bool armed = false; // the press that switched the notebook on is over
  static uint32_t pressed_at;
  if (in & X_PWR_INT) armed = true;
  else if (armed && !power_pressed) {
    power_taken = false;
    pressed_at = ms_now();
    power_pressed = true;
  }
  if (power_pressed && !power_taken && ms_since(pressed_at) >= POWER_APP_MS) {
    power_kill();
    power_pressed = false;
    armed = false;
  }
}

static void poll_backlight(void) {
  if (panel_on && !(out & X_BL_EN) && ms_since(panel_on_at) >= BL_ON_MS) out_set(X_BL_EN, true);
}

static void poll_usb_fault(uint16_t in) {
  static bool fault = false;
  bool f = !(in & X_USB_FAULT);
  if (f != fault) d_println(f ? "USB ports: overload" : "USB ports: overload is over");
  fault = f;
}

static void notebook_task(void *param) {
  (void) param;
  brightness_apply();
  uint16_t in;
  hp_in = x_read(&in) && (in & X_HP_DET);
  headphones_apply(hp_in);
  speakers_apply(hp_in);
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(POLL_MS));
    if (!x_read(&in)) continue;
    poll_power(in);
    poll_headphones(in);
    poll_buttons(in);
    poll_backlight();
    poll_usb_fault(in);
  }
}

// ---- APP ----

void board_notebook_begin(void) {
  uint8_t rec[NB_RECORD_SIZE];
  nb_levels_default(&levels);
  // the expander keeps its state over a reboot of the MCU: the backlight and the panel go off here
  out = 0xFFFF & ~(X_SPK_EN | X_PANEL_EN | X_BL_EN);
  i2c_bus_lock();
  for (uint8_t i = 0; i < 5 && !has_expander; i++) {
    if (i) ms_delay(10);
    has_expander = tca9535_begin(X_OUTPUTS, out);
  }
  for (uint8_t i = 0; i < NB_RECORD_SIZE; i++) rec[i] = eeprom24_read(EEPROM_LEVELS + i);
  i2c_bus_unlock();
  panel_off_at = ms_now();
  bool saved = nb_record_parse(rec, &levels);
  d_printf("Notebook: speakers %u, headphones %u, brightness %u%s", levels.spk, levels.hp, levels.bri,
           saved ? "" : " (defaults)"); d_println();
  if (!has_expander) {
    d_println("TCA9535 unavailable. Please check soldering.");
    return;
  }
  // now, not with the other tasks: the power button works while the first core loads
  if (xTaskCreateAffinitySet(notebook_task, "NOTEBOOK", NOTEBOOK_TASK_STACK, NULL, NOTEBOOK_TASK_PRIORITY, 1 << 0, NULL) != pdPASS) {
    panic("Unable to create NOTEBOOK task");
  }
}

static void levels_save(void) {
  save_wanted = false;
  nb_levels_t l = levels;
  uint8_t rec[NB_RECORD_SIZE];
  nb_record_pack(&l, rec);
  bool ok = true;
  for (uint8_t i = 0; i < NB_RECORD_SIZE && ok; i++) {
    i2c_bus_lock(); // a byte at a time (5 ms each): the task must not miss a short press of the power button
    ok = eeprom24_write(EEPROM_LEVELS + i, rec[i]);
    i2c_bus_unlock();
  }
  if (!ok) d_println("Notebook: the levels are not saved (EEPROM)");
}

static void power_off(void) {
  power_taken = true;
  d_println("Power button: off");
  if (!msc_active()) { // else the card is the PC's
    bk_flush();
    core_eeprom_flush();
    sd1_sync_before_reboot();
  }
  if (save_wanted) levels_save();
  d_flush();
  board_panel_dark();
  power_kill();
  // still here: the supply was not cut
  d_println("Power button: the power stays on");
  power_pressed = false;
}

static void show_level(uint8_t kind) {
  if (is_osd || msc_active()) return; // the menu is not drawn over
  char text[8];
  uint8_t l = kind == TOAST_BRI ? levels.bri : kind == TOAST_HP ? levels.hp : levels.spk;
  unsigned pct = l * 100u / (kind == TOAST_BRI ? NB_BRI_MAX : NB_VOL_MAX);
  if (l) snprintf(text, sizeof(text), "%u%%", pct); else strcpy(text, "Off");
  dialog_toast(kind == TOAST_BRI ? "Brightness" : kind == TOAST_HP ? "Headphones" : "Speakers", text);
}

void board_notebook_tick(void) {
  if (power_pressed && !power_taken) power_off();
  uint8_t t = toast;
  if (t != TOAST_NONE) {
    toast = TOAST_NONE;
    show_level(t);
  }
  if (save_wanted && ms_since(changed_at) >= SAVE_MS) levels_save();
}

// ---- the panel ----

bool board_panel_is_on(void) {
  return panel_on;
}

void board_panel_on(void) {
  if (!has_expander || panel_on) return;
  while (ms_since(panel_off_at) < PANEL_OFF_MS) ms_delay(1);
  if (!out_set(X_PANEL_EN, true)) return;
  panel_on_at = ms_now();
  panel_on = true; // the backlight follows from the task
}

void board_panel_dark(void) {
  if (!panel_on) return;
  panel_on = false;
  out_set(X_BL_EN, false);
  ms_delay(BL_OFF_MS);
}

void board_panel_off(void) {
  out_set(X_PANEL_EN | X_BL_EN, false);
  panel_off_at = ms_now();
}

// ---- AT+KARABAS=state ----

bool board_state_line(char *line, size_t size) {
  uint16_t in = 0;
  int mv = 0, ma = 0;
  bool x = has_expander && x_read(&in);
  i2c_bus_lock();
  bool bat = ina226_read(&mv, &ma);
  i2c_bus_unlock();
  snprintf(line, size, "+KARABAS:notebook;expander=%u;in=%04X;out=%04X;spk=%u;hp=%u;bri=%u;panel=%u;adapter=%u;charge=%u;"
           "battery=%u;mv=%d;ma=%d\r\n", x ? 1 : 0, in, out, levels.spk, levels.hp, levels.bri, panel_on ? 1 : 0,
           x && !(in & X_PD_OK) ? 1 : 0, x && !(in & (X_PD_OK | X_CHG)) ? 1 : 0, bat ? 1 : 0, mv, ma);
  return true;
}

#endif // HW_ID_NOTEBOOK
