#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// File mounter (`F` OSD items): the image file of a slot stays open, and the core reads and
// writes its 512-byte sectors through the IMG_* commands (docs/protocol.md, section "File
// mounter").

#define IMG_SECTOR_SIZE 512

// IMG_SEC from the fpga: the request
#define IMG_REQ_READ 1
#define IMG_REQ_WRITE 2
// IMG_SEC to the fpga: the result
#define IMG_RES_DONE 1
#define IMG_RES_ERROR 2
#define IMG_RES_PROTECTED 3 // a write to a write protected image (cores with LINK_CAP_IMG_WP)

void img_register_handlers();
// open the file of the slot (dir + filename, if is_mounted) and send its size to the fpga;
// a slot without a file is sent with size 0 (no image / ejected)
void img_mount(uint8_t slot);
// close the files of all slots (another core is loaded)
void img_close_all();
// the FIL of the image of a slot; a closed one (sd_is_open() false) if the slot has none
FIL *img_slot_file(uint8_t slot);
// serve a sector request of the fpga, called from the main loop
void img_tick();
// the sectors written so far, all slots (bk_flush() counts the ones of a flush)
uint32_t img_writes();
// the loaded core has a slot in the two-disk mode (kgo2 "sd2", lib/common/two_disks.h)
bool img_two_disks();
// set the second card up again after AT+KARABAS=sd2test
void img_two_disks_resume();

#ifdef __cplusplus
}
#endif
