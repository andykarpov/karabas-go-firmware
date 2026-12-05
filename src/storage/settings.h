#pragma once

#include <stddef.h>
#include "types.h"
#include "ini_update.h"

#ifdef __cplusplus
extern "C" {
#endif

extern setup_t hw_setup;

void load_setup();
// writes the values of the OSD Settings screens that differ from hw_setup into karabas.ini,
// keeping the rest of the file, then sets hw_setup to s
bool save_setup(const setup_t *s);

// karabas.ini as a whole (free() it; NULL: no card, MSC, or not valid), and several values written
// at once (one rewrite of the file)
char *settings_ini_text(size_t *len);
// msc mode: keep karabas.ini before the PC gets the card; settings_ini_text() then gives a copy of it
void settings_msc_keep_ini(void);
bool settings_ini_set_items(kg_ini_item_t *items, uint8_t count);

// writes the items (kg_ini_update) into the ini file path through tmp, keeping the rest of it;
// false if a line of the old file is longer than line_max, or the save failed (APP only: the
// shared FIL, sd_tmp_open)
bool ini_file_update(const char *path, const char *tmp, kg_ini_item_t *items, uint8_t count, size_t line_max);

#ifdef __cplusplus
}
#endif
