// lib/common/fw_slots over the pico-sdk flash calls (storage/fw_flash.h). While the image is
// written core 1 is parked: the USB loop (in RAM) sees park_req and waits in RAM with its
// interrupts off until it is let go, once for all of the image (the board starts again after it;
// the USB host is gone meanwhile). Each sector is erased / programmed by APP with its interrupts
// off (~50 ms); the card is read between them. The FreeRTOS ticks are mostly lost meanwhile, so
// the watchdog of debug=1 is fed here (hang_feed): its task sleeps on the ticks (the bench,
// 2026-12-05: it went off after 1.5 s, the image half written).
#include <stdlib.h>
#include <string.h>
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "fw_slots.h"
#include "storage/fw_flash.h"
#include "board/chip.h"
#include "diag/hang_diag.h"
#include "ms_time.h"
#include "config.h"
#include "main.h"

static bool slots;

void fw_flash_init(void) {
  // 9F: the JEDEC id, byte 3 the capacity (2^n bytes; 0x18 the 25Q128)
  uint8_t tx[4] = { 0x9F, 0, 0, 0 }, rx[4] = { 0 };
  uint32_t irq = save_and_disable_interrupts();
  flash_do_cmd(tx, rx, sizeof(tx));
  restore_interrupts(irq);
  slots = rx[3] >= 0x18 && rx[3] < 0x20;
}

bool fw_flash_slots(void) { return slots; }

static const uint8_t *fl_read(uint32_t ofs) { return (const uint8_t *) (XIP_BASE + ofs); }
static void fl_erase(uint32_t ofs, uint32_t len) { flash_range_erase(ofs, len); }
static void fl_program(uint32_t ofs, const uint8_t *data, uint32_t len) { flash_range_program(ofs, data, len); }
static fw_flash_ops_t ops = { fl_read, fl_erase, fl_program, 0 };

static volatile bool park_req, parked;

// core 1, from the USB loop: parked while APP writes the flash
void __not_in_flash_func(fw_flash_core1_tick)(void) {
  if (!park_req) return;
  uint32_t irq = save_and_disable_interrupts();
  parked = true;
  __sev();
  while (park_req) __wfe();
  parked = false;
  restore_interrupts(irq);
}

static bool park(void) {
  park_req = true;
  __sev();
  uint32_t t = ms_now();
  while (!parked && ms_since(t) < 1000) {}
  return parked;
}

static void unpark(void) {
  park_req = false;
  __sev();
}

static uint8_t stage(FIL *f) {
  static fw_hdr_t hdr;
  UINT got;
  if (f_lseek(f, 0) != FR_OK) return 4;
  uint32_t size = (uint32_t) f_size(f);
  for (uint32_t k = 0; k * FW_SECTOR < size; k++) {
    uint32_t len = size - k * FW_SECTOR < FW_SECTOR ? size - k * FW_SECTOR : FW_SECTOR;
    if (f_read(f, ops.buf, len, &got) != FR_OK || got != len) return 4;
    if (k == 0) {
      memcpy(&hdr, ops.buf, sizeof(hdr));
      if (!fw_hdr_ok(&hdr, HW_ID) || size != FW_HDR_SIZE + hdr.size) return 2;
    }
    uint32_t irq = save_and_disable_interrupts();
    bool ok = fw_stage_sector(&ops, k, ops.buf, len);
    restore_interrupts(irq);
    if (!ok) return 4;
    hang_mark(0xF000 | (k & 0xFF));   // APP alive (the watchdog of debug=1)
    hang_feed();
  }
  uint32_t irq = save_and_disable_interrupts();
  bool ok = fw_stage_end(&ops, &hdr, HW_ID);
  restore_interrupts(irq);
  hang_feed();
  if (!ok) return 2;
  d_printf("UPDATE: firmware %.16s staged, %lu bytes", hdr.version, (unsigned long) hdr.size); d_println();
  return 0;
}

uint8_t fw_flash_stage(FIL *f) {
  if (!slots) return 4;
  ops.buf = malloc(FW_SECTOR);     // for the staging only (the heap is short)
  if (!ops.buf) return 4;
  uint8_t st = park() ? stage(f) : 4;
  unpark();
  free(ops.buf);
  ops.buf = 0;
  return st;
}
