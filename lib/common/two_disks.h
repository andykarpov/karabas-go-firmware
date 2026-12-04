#pragma once

// The two-disk mode of a file slot (kgo2 F item flag "sd2", KG2_ITEM_SD2): the core is given one
// block device of 2^32 sectors, which the firmware splits:
//   00000000 .. 7FFFFFFF  the image of the slot (mounted in the OSD, as always)
//   80000000 .. FFFFFFFD  the whole second SD card: its sector n is 80000000 + n
//   FFFFFFFE              the service sector, read only: the sizes of both, their change counters,
//                         write protection (big-endian, td_service())
//   FFFFFFFF              nothing
// The size is sent once, when the core is loaded: an image change or a card change is not an
// eject for the core, only a counter in the service sector.
//
// The write latch: after a change of a medium, writes to it fail until the core reads the service
// sector, so the data of the old medium never goes to the new one. Every change sets it but the
// first mount of the image and the first card found since the core was loaded: software that does
// not know the mode writes until a medium changes, then gets errors (it would write the old medium's
// data to the new one). It outlives a reset of the machine (the core's own, the MCU does not see it).
//
// Pure C: the firmware does the I/O (storage/img_mount.c), test/test_two_disks checks this part.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TD_SD2_BASE 0x80000000u
#define TD_SVC_LBA 0xFFFFFFFEu
#define TD_SECTORS 0xFFFFFFFFu  // the size of the device the core is given, in sectors
#define TD_MAGIC 0x4D564432u    // the first 4 bytes of the service sector ("MVD2")
#define TD_VERSION 1
#define TD_SVC_SIZE 26          // the bytes of the service sector that are valid (version 1)

typedef enum {
  TD_IMG,  // the image, at *local
  TD_SD2,  // the second card, at *local
  TD_SVC,  // the service sector: td_service()
  TD_FAIL, // an error (no medium, past its end, a latched write, a write of the service sector)
} td_target_t;

typedef struct {
  uint32_t img_sectors;  // 0: no image
  uint32_t img_changes;
  uint32_t sd2_sectors;  // 0: no card
  uint32_t sd2_changes;
  bool img_wp, sd2_wp;
  bool img_latch, sd2_latch;
} td_state_t;

// the core is loaded: no media, nothing counted, no latch
void td_reset(td_state_t *s);
// an image was mounted (sectors > 0) or ejected (0); counted even if the size is the same
void td_img_changed(td_state_t *s, uint32_t sectors, bool wp);
// a card was found (sectors > 0) or is gone (0)
void td_sd2_changed(td_state_t *s, uint32_t sectors);
// where one sector request goes; *local: the sector on the image / card
td_target_t td_route(const td_state_t *s, uint32_t lba, bool write, uint32_t *local);
// the service sector (512 bytes); reading it lifts both latches
void td_service(td_state_t *s, uint8_t out[512]);

#ifdef __cplusplus
}
#endif
