#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The IDE drive of the MiST scheme (cores with link v2 target 09 HDD, caps bit 11: the Amiga core
// nanomig-aga). The core holds the task file, the status and the sector fifo; the firmware runs the
// ATA commands on an HDF file (third_party/mist_hdd, hdd.c of mist-firmware, GPL-3) in the link
// service, when the core raises IRQ bit 9. The F item of slot IDE_HDD_SLOT is the master of the
// primary channel (unit 0): its file is opened here, the core gets no IMG mount for it.

#define IDE_HDD_SLOT 4

void ide_hdd_register(void);       // at start: the handler of the requests of the core
bool ide_hdd_slot(uint8_t slot);   // the slot is a drive of target 09 in the running core
void ide_hdd_mount(uint8_t slot);  // open the file of the slot (or eject it)
void ide_hdd_close(void);          // close the files (another core is loaded)
void ide_hdd_tick(void);           // the main loop: sync the file once the writes stop

#ifdef __cplusplus
}
#endif
