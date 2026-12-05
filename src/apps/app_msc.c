#include "config.h"
#include "types.h"
#include "main.h"
#include "apps/app_msc.h"
#include "ui/ui2.h"
#include "ui/osd2.h"

// the screen of the USB mass storage mode: the boot core shows it while the PC has the SD card
// (msc_check_boot), nothing else runs until the card is ejected

#define MSC_LINES 6 // each line centered

static const char *const lines[MSC_LINES] = {
  "The SD card is connected to the",
  "PC as a USB drive.",
  "",
  "Eject it on the PC to return",
  "to the menu.",
  "",
};
static const char *const lines2[MSC_LINES] = {
  "The second SD card (FPGA slot)",
  "is connected to the PC as a",
  "USB drive.",
  "",
  "Eject it on the PC to return",
  "to the menu.",
};
static const char *const lines_failed[MSC_LINES] = {
  "The second SD card (FPGA slot)",
  "is not found.",
  "",
  "Back to the menu...",
  "",
  "",
};

static const char *const *msc_lines() {
  if (msc_failed()) return lines_failed;
  return msc_card() == 2 ? lines2 : lines;
}

void app_msc_overlay() {
  if (!osd2_active()) return;
  ui2_screen_note("USB mass storage", NULL, false);
  ui2_center(MSC_LINES, 0);
  const char *const *l = msc_lines();
  for (uint8_t i = 0; i < MSC_LINES; i++) ui2_text_center(i, l[i]); // each line in the middle
  ui2_done();
}

void app_msc_on_keyboard() {
}
