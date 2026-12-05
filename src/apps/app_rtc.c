#include "config.h"
#include "types.h"
#include "main.h"
#include "apps/app_setup.h"
#include "input/usb_hid_keys.h"
#include "input/sega.h"
#include "masked_input.h"
#include "time_zone.h"
#include "apps/app_rtc.h"
#include "ui/osd2.h"
#include "ui/ui2.h"
#include "apps/clock_edit.h"

// Setup > Setup RTC: the date and the time are typed into masked fields. Up / Down / Tab move
// between the fields and the buttons, Left / Right move the cursor (or pick a button). The BOOT
// core (the ESP is behind it) has the time zone (karabas.ini [setup] tz) and NTP sync, which sets
// the clock from NTP; Save and Sync write the time zone, Cancel drops it. The editing itself is
// apps/clock_edit, shared with the Clock page of the graphic setup.

enum { F_DATE, F_TIME, F_TZ, F_SAVE, F_CANCEL, F_SYNC, F_COUNT };

static uint8_t focus;

// the time zone and Sync
static bool has_ntp() {
  return core.type == CORE_TYPE_BOOT;
}

static bool focusable(uint8_t f) {
  return has_ntp() || (f != F_TZ && f != F_SYNC);
}

// the next focusable item, round
static uint8_t focus_step(uint8_t f, int d) {
  do f = (f + F_COUNT + d) % F_COUNT; while (!focusable(f));
  return f;
}

static void draw(void) {
  if (!osd2_active()) return;
  const kg_field_t *d = ce_field(CE_DATE), *t = ce_field(CE_TIME);
  ui2_center(0, 0);
  for (uint8_t r = 0; r < UI2_ROWS; r++) ui2_text(r, "", 0);
  // the fields and the buttons in the middle (the message rows under them fit below)
  ui2_center(has_ntp() ? 6 : 5, 214); // the labels, the fields, the notes in one column
  ui2_field(0, "Date", d->text, d->pos, focus == F_DATE, "DD.MM.YYYY");
  ui2_field(1, "Time", t->text, t->pos, focus == F_TIME, "HH:MM");
  uint8_t row = 2;
  if (has_ntp()) {
    char v[16], tz[10];
    kg_tz_format(ce_tz(), tz, sizeof(tz));
    snprintf(v, sizeof(v), "UTC%s", tz);
    uint8_t fl = focus == F_TZ ? UI2_SEL : 0;
    ui2_row(row, "Zone", v, NULL, fl);
    ui2_note(row++, "for NTP", fl); // under the notes of the date and the time

  }
  static const char *const btn[] = { "Save", "Cancel", "NTP sync" };
  ui2_buttons(row + 1, btn, has_ntp() ? 3 : 2, focus >= F_SAVE ? focus - F_SAVE : -1);
  uint8_t kind;
  const char *status = ce_message(&kind);
  if (status) ui2_text(row + 3, status, kind == CE_MSG_ERROR ? UI2_SEL : 0);
  if (focus == F_TZ) ui2_text(row + 4, "UTC offset, no summer time", UI2_DIM);
  else if (focus == F_SYNC) ui2_text(row + 4, "The time from NTP over Wi-Fi", UI2_DIM);
  ui2_done();
}

void app_rtc_overlay() {
  ce_open();
  focus = F_DATE;
  if (!osd2_active()) return;
  ui2_screen("Setup RTC");
  ui2_hint("Digits: edit, Up / Down: next", "Enter: OK, Esc: cancel");
  draw();
}

static void leave() {
  ce_close();
  osd_state = app_setup_back();
}

void app_rtc_on_keyboard() {
  uint8_t typed = usb_keyboard_report.keycode[0]; // 0: the key comes from the joystick
  uint8_t key = ui_nav_key();
  bool up = key == KEY_UP;
  bool down = key == KEY_DOWN || key == KEY_TAB;
  bool left = key == KEY_LEFT;
  bool right = key == KEY_RIGHT;
  bool enter = key == KEY_ENTER;
  bool esc = key == KEY_ESC;
  bool field = focus == F_DATE || focus == F_TIME;
  uint8_t f = focus == F_TIME ? CE_TIME : CE_DATE;
  bool button = focus >= F_SAVE;
  char digit = ce_key_digit(typed);

  if (esc) {
    leave();
    return;
  }
  if (field && !typed && (up || down)) {
    // the joystick has no digits: Up / Down turn the one under the cursor
    ce_turn(f, up ? 1 : -1);
  } else if (up) {
    // the buttons are one row: from them to the last field, from the first field to the last button
    focus = focus_step(button ? F_SAVE : focus, -1);
  } else if (down) {
    focus = focus_step(focus, 1);
  } else if (field && digit) {
    if (ce_type(f, digit)) focus = focus_step(focus, 1);
  } else if (field && (left || key == KEY_BACKSPACE)) {
    kg_field_left(ce_field(f));
  } else if (field && right) {
    kg_field_right(ce_field(f));
  } else if (focus == F_TZ && (left || right)) {
    ce_tz_step(right ? 1 : -1);
  } else if (button && (left || right)) {
    do focus = F_SAVE + (focus - F_SAVE + (right ? 1 : 2)) % 3; while (!focusable(focus));
  } else if (enter && !button) {
    focus = focus_step(focus, 1);
  } else if (enter && focus == F_SAVE) {
    uint8_t bad;
    if (ce_set_clock(&bad)) { leave(); return; }
    if (bad != CE_NO_FIELD) focus = bad == CE_TIME ? F_TIME : F_DATE;
  } else if (enter && focus == F_CANCEL) {
    leave();
    return;
  } else if (enter && focus == F_SYNC) {
    ce_sync();
  } else {
    return;
  }
  draw();
}

void app_rtc_tick() {
  if (ce_tick()) draw();
}
