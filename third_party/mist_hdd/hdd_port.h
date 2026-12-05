// karabas: the port of hdd.c (mist-firmware) to the Karabas Go firmware, in place of the MiST
// headers (hardware.h, fpga.h, fat_compat.h, idxfile.h, swab.h, utils.h, debug.h).
//
// The firmware implements it in src/storage/ide_hdd.c (target 09 HDD of MCU link v2, docs/link_v2.md
// 5.10), the host test in test/test_mist_hdd with a model of the core. No pico-sdk here.

#ifndef HDD_PORT_H
#define HDD_PORT_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "ff.h"

// the ATAPI / CD-ROM / CD audio part of hdd.c: off, the core has no ATAPI (nanomig-aga 26120203);
// on, it needs cue_parser.c of mist-firmware, which is not taken
#ifndef HDD_CDROM
#define HDD_CDROM 0
#endif

#define SD_NO_DIRECT_MODE                  // no transfers from the SD card straight to the FPGA
#define SECTOR_BUFFER_SIZE (16 * 512)      // a READ / WRITE MULTIPLE block of 16 sectors (IDENTIFY word 47)
// karabas: SECTOR_BUFFER_SIZE bytes, 4-aligned (the RDB blocks are built in it); set by the port only
// while a hard file is open (HandleHDD finds no unit present otherwise)
extern unsigned char *sector_buffer;

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

static inline uint32_t swab32(uint32_t v) { return __builtin_bswap32(v); }

// the image: a FatFs file (MiST IDXFile without its cluster index)
typedef struct {
  FIL file;
} IDXFile;
extern IDXFile *sd_image;                                  // per unit (HARDFILES); karabas: set by the port as sector_buffer
FRESULT IDXOpen(IDXFile *f, const char *name, BYTE mode); // read only when the file or its slot is
static inline void IDXIndex(IDXFile *f) { (void) f; }

// n sectors at the file position; a short read is padded with zeros and is an error
static inline FRESULT FileReadBlockEx(FIL *f, unsigned char *buf, unsigned n) {
  UINT br = 0;
  FRESULT res = f_read(f, buf, n * 512, &br);
  if (br < n * 512) memset(buf + br, 0, n * 512 - br);
  return res == FR_OK && br < n * 512 ? FR_DISK_ERR : res;
}
static inline FRESULT FileReadBlock(FIL *f, unsigned char *buf) { return FileReadBlockEx(f, buf, 1); }

// the FPGA side: the hdd_* signals of ide.v
#define HDD_FPGA_GONE 0x80                        // hdd_wait_fpga(): the core does not answer (replaced)
unsigned char GetFPGAStatus(void);                // CMD_IDECMD / CMD_IDEDAT of hdd.h
// the next request of the core (CMD_IDECMD / CMD_IDEDAT); 0 after a timeout, HDD_FPGA_GONE when the
// core no longer has the target
unsigned char hdd_wait_fpga(void);
void hdd_tf_read(unsigned char words[16]);        // registers 0..7, high byte (bit 0 secondary) first
void hdd_tf_write(unsigned char addr, const unsigned char *regs, unsigned char n);
void hdd_status_write(unsigned char status);
void hdd_data_write(const unsigned char *buf, unsigned len); // into the fifo, in byte order
void hdd_data_read(unsigned char *buf, unsigned words);      // out of the fifo, in byte order
void hdd_led(bool on);
void hdd_file_written(FIL *f);                    // synced when the writes stop
void hdd_log(const char *fmt, ...);

#define DISKLED_ON hdd_led(true);
#define DISKLED_OFF hdd_led(false);

#ifdef HDD_DEBUG
#define hdd_debugf(...) hdd_log(__VA_ARGS__)
#else
#define hdd_debugf(...) do { if (0) hdd_log(__VA_ARGS__); } while (0)
#endif
#define iprintf(...) hdd_log(__VA_ARGS__)

#endif // HDD_PORT_H
