#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "types.h"
#include "fpga/link_api.h"

#ifdef __cplusplus
extern "C" {
#endif

extern core_item_t core;
extern core_file_slot_t file_slots[MAX_FILE_SLOTS];

// configure the fpga with a core file and load its settings and roms
void do_configure(const char* filename);
// ... through the boot core, which clears the SRAM: another core takes over from a running one
void do_configure_clean(const char* filename);
// the current core again, through the boot core, which clears the SRAM
void do_reload(void);
// kgo2: deletes the user's settings of the core (/config/<id>.ini, .eep) and starts it again
void core_reset_settings(void);
void read_core(const char* filename);
void read_roms(const char* filename);

// SYS reload of the core: reload the current core (zx next hard reset); core id CORE_LOAD_FAULT_ID
// from any core: a part of its ROMs was lost (BaseConf: its queue of ROM bytes overflowed), reload
#define CORE_LOAD_FAULT_ID 0xFE
void flashboot(uint8_t data);
// main loop: reload the core when the last load dropped data (link_load_lost)
void core_load_fault_poll(void);

void core_send(uint8_t pos);
// the name of the option j of an osd item ("" if it has none)
const char *core_osd_option(const core_osd_t *o, uint8_t j);
// the byte sent to the core for the value of the osd item pos (its option value)
uint8_t core_osd_value(uint8_t pos);
// the osd item pos is a file item (F: the file mounter, FL: the ioctl file loader)
bool core_osd_is_file(uint8_t pos);
// the osd item pos takes the cursor of the core menu: it has options, it is a file item or a page
// entry
bool core_osd_selectable(uint8_t pos);
// the osd item pos is drawn in the menu (on its page): not a hidden trigger, and its show_if
// condition met (an enable_if item is always drawn)
bool core_osd_shown(uint8_t pos);
// ... and its enable_if condition met too (else drawn grey, the cursor skips it)
bool core_osd_enabled(uint8_t pos);
// the page entry (M item) that opens page, -1 if none
int core_osd_page_entry(uint8_t page);
// the option of the osd item pos one up (d = 1) or down (d = -1), around the ends: sent to the
// core, a switch is saved into the core file later (core.osd_need_save)
void core_osd_change(uint8_t pos, int d);
// ... to the option n (below options_len), the same way
void core_osd_set(uint8_t pos, uint8_t n);
// the F osd item pos can be a physical floppy drive (its flag, and the board has the connector)
bool core_osd_can_phys(uint8_t pos);
// filename is a physical drive (":phys0" / ":phys1") that the F osd item pos can be
bool core_osd_phys(uint8_t pos, const char *filename);
// send the file of an ioctl slot (FL osd item: dir + filename) to the fpga; with a progress popup
// titled popup (NULL: none) if the file has popup_min bytes or more. true if the popup was shown
bool core_ioctl_send(uint8_t slot, const char *popup, uint32_t popup_min);
// len bytes of f from its position (UINT32_MAX: to its end) to the core at addr through
// link_load_data() of kind (the ROMs, the file loader, ioctl), read into the bitstream buffer; progress
// (if any) every 32 KB and at the end, crc (if any) updated with the bytes. The bytes sent.
typedef void (*core_send_progress_t)(uint32_t sent, void *ctx);
uint32_t core_send_file(FIL *f, uint32_t len, link_load_kind_t kind, uint32_t addr,
  core_send_progress_t progress, void *ctx, uint32_t *crc);
// a core_send_progress_t: the loading popup, ctx is the size of the file (uint32_t)
void core_loading_popup(uint32_t sent, void *ctx);
void core_send_all();
void core_trigger(uint8_t pos);
// the Reset trigger of the core menu (a T item named "Reset...", as core_trigger() knows it); -1 none
int core_reset_item(void);
// the EEPROM of banks 4..254 (in the core file): saved by the tick when the core stops changing
// it; flush before another core or a reboot. false: not saved (no card, a write error)
void core_eeprom_tick(void);
bool core_eeprom_flush(void);

#ifdef __cplusplus
}
#endif
