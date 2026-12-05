#pragma once

// The firmware in two slots of the flash (the update from the boot menu, karabas-go-core-menu
// docs/PLAN.md Ф7). Layout 2: all of it in the first 2 MB, the same on every board, as some boards
// have a 25Q16 (2 MB) and most a 25Q128 (16 MB; the rest of it is not used). Layout 1 (B at
// 0x410000, v26120501) was 16 MB only: a 25Q16 ignores the high address bits (its datasheets), so
// its B would be A: the zero sector of B in that uf2 would wipe A.
//
//   0x000000  the bootloader (boot/, with the boot2 of the bootrom), never written by an update
//   0x00F000  the boot info (fw_boot_info_t, tools/fw_pack.py): the layout of that bootloader
//   0x010000  slot A: the image that runs (a header page, the program linked at 0x10010100)
//   0x100000  slot B: a new image, staged by the firmware (RPC UPDATE FW_APPLY)
//   0x1F0000  not used (64 KB)
//
// An image is a header page (fw_hdr_t, the rest 0xFF) and the program. The firmware writes B with
// its header page last (B valid = an update waits) and reboots; the bootloader copies B into A with
// A's header page last, checks A, then erases B's first sector. A power cut at any point leaves B
// valid (the copy is done again) or A complete; the boot path reads the two headers only.
//
// Pure C over fw_flash_ops_t (the pico-sdk flash calls in boot/ and src/, an array in the tests).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FW_FLASH_SIZE  0x200000u      // 2 MB: the 25Q16, the least of the boards
#define FW_BOOT_SIZE   0x10000u       // the bootloader and its boot info
#define FW_BOOT_INFO   0x00F000u      // fw_boot_info_t: the last sector of the bootloader's room
#define FW_SLOT_A      0x010000u
#define FW_SLOT_B      0x100000u
#define FW_SLOT_SIZE   0x0F0000u      // a slot: the header page and the program (960 KB)
#define FW_HDR_SIZE    0x100u
#define FW_SECTOR      0x1000u        // erase
#define FW_PAGE        0x100u         // program
#define FW_XIP_BASE    0x10000000u
#define FW_LINK_ADDR   (FW_XIP_BASE + FW_SLOT_A + FW_HDR_SIZE)   // the vector table of the program
#define FW_MAGIC       0x5746474Bu    // "KGFW"
#define FW_BOOT_MAGIC  0x4C42474Bu    // "KGBL"
#define FW_LAYOUT      2

typedef struct {
  uint32_t magic;       // FW_MAGIC
  uint16_t layout;      // FW_LAYOUT
  uint8_t hw_id;        // the board (HW_ID)
  uint8_t reserved;
  uint32_t link_addr;   // FW_LINK_ADDR
  uint32_t size;        // the program, bytes after the header page
  uint32_t crc;         // crc32 of the program
  char version[16];     // BUILD_VER, NUL padded
  uint32_t hdr_crc;     // crc32 of the bytes above
} fw_hdr_t;

// at FW_BOOT_INFO, written with the bootloader (the uf2): the firmware stages an update only for a
// bootloader of its layout (the one of v26120501 has none: one BOOTSEL to the new one)
typedef struct {
  uint32_t magic;       // FW_BOOT_MAGIC
  uint16_t layout;      // FW_LAYOUT
  uint16_t reserved;    // 0xFFFF
} fw_boot_info_t;

// the flash: offsets from its start; read gives the bytes (XIP), erase whole sectors, program
// whole pages from RAM; buf: FW_SECTOR bytes of RAM for a sector on its way (the firmware
// allocates it while staging only: its heap has no 4 KB to spare for good)
typedef struct {
  const uint8_t *(*read)(uint32_t ofs);
  void (*erase)(uint32_t ofs, uint32_t len);
  void (*program)(uint32_t ofs, const uint8_t *data, uint32_t len);
  uint8_t *buf;
} fw_flash_ops_t;

// the boot info of a bootloader of this layout
bool fw_boot_info_ok(const fw_boot_info_t *b);
// a header fit for this layout; hw_id 0: any board
bool fw_hdr_ok(const fw_hdr_t *h, uint8_t hw_id);
// the header of a new image (the tools write the same in tools/fw_pack.py)
void fw_hdr_make(fw_hdr_t *h, uint8_t hw_id, const char *version, const uint8_t *prog, uint32_t size);
// crc32 of a slot's program as the header says
uint32_t fw_slot_crc(const fw_flash_ops_t *f, uint32_t slot, uint32_t size);

// The bootloader: an update waiting in B copied into A. true: A has a valid header (start it).
bool fw_boot(const fw_flash_ops_t *f);

// The firmware staging an image into B, a sector at a time (image bytes k * FW_SECTOR..., the last
// one shorter); the header page of sector 0 is kept back until fw_stage_end, which checks the
// program and writes it. false: the image is not fit (B left without a valid header).
// data may be f->buf itself
bool fw_stage_sector(const fw_flash_ops_t *f, uint32_t k, const uint8_t *data, uint32_t len);
bool fw_stage_end(const fw_flash_ops_t *f, const fw_hdr_t *h, uint8_t hw_id);

#ifdef __cplusplus
}
#endif
