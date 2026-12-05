#include "main.h"
#include "ui/dialog.h"
#include "ui/osd_ui.h"
#include "ui/osd2.h"
#include "ui/ui2.h"

// the dialogs on the bitmap OSD (ui2); nothing on a core without it

void dialog_toast(const char *title, const char *text) {
  if (!osd2_active()) return;
  ui2_toast(title, text);
  ui_popup_start(); // hidden after 500 ms (the popup off ends the window)
}

void dialog_progress(const char *title, uint32_t val, uint32_t max) {
  if (!osd2_active()) return;
  ui2_box_progress(title, val, max);
  if (is_osd) osd2_flush(); else ui2_box_popup();
}

void dialog_loading(uint32_t val, uint32_t max) {
  dialog_progress("Loading...", val, max);
}

void dialog_hide(void) {
  osd2_popup(0, 0, 0, 0, 0, false);
}

// the ROM line of the load screen: in the menu (open) or as a popup
static void load_box(const char *text) {
  ui2_box("Loading ROMs", text, true);
  if (is_osd) osd2_flush(); else ui2_box_popup();
}

void dialog_load_screen(void) {
  if (!osd2_active()) return;
  ui2_box("Loading ROMs", "ROM 1", true);
  ui2_box_popup();
}

void dialog_load_rom(uint32_t idx) {
  if (!osd2_active()) return;
  char t[24];
  snprintf(t, sizeof(t), "ROM %lu", (unsigned long) idx + 1);
  load_box(t);
}

void dialog_load_rom_sent(uint32_t idx, uint32_t sent) {
  if (!osd2_active()) return;
  char t[32];
  snprintf(t, sizeof(t), "ROM %lu: %lu bytes", (unsigned long) idx + 1, (unsigned long) sent);
  load_box(t);
}

void dialog_load_rom_missing(uint32_t idx) {
  if (!osd2_active()) return;
  char t[32];
  snprintf(t, sizeof(t), "ROM %lu: no file", (unsigned long) idx + 1);
  load_box(t);
}

void dialog_box(dialog_kind_t kind, const char *title, const char *text) {
  if (!osd2_active()) return;
  ui2_box(title, text, kind != DIALOG_BUSY);
  osd2_flush();
}

void dialog_notice(const char *title, const char *text) {
  if (!osd2_active()) return;
  ui2_box(title, text, true);
  ui2_box_popup();
}
