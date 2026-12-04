// lib/common/fw_slots over the pico-sdk flash calls (storage/fw_flash.h). The erase / program run
// in flash_safe_execute: core 1 (the USB task, running from RAM) is held and the interrupts are off
// for each sector (~50 ms); the APP task waits that long, the link and the card with it. Each call
// makes a helper task on core 1 that deletes itself; APP and USB never block, so the idle task frees
// it only when APP sleeps a tick after each sector (else ~80 helpers of an image eat the heap). The
// whole image takes a few seconds; APP marks itself alive per sector (diag/hang_diag).
#include <string.h>
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/flash.h"
#include "fw_slots.h"
#include "storage/fw_flash.h"
#include "FreeRTOS.h"
#include "task.h"
#include "board/chip.h"
#include "diag/hang_diag.h"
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
static const fw_flash_ops_t ops = { fl_read, fl_erase, fl_program };

static uint8_t sector[FW_SECTOR];
static struct {
  uint32_t k, len;
  const fw_hdr_t *hdr;
  bool ok;
} job;

static void do_sector(void *p) { (void) p; job.ok = fw_stage_sector(&ops, job.k, sector, job.len); }
static void do_end(void *p) { (void) p; job.ok = fw_stage_end(&ops, job.hdr, HW_ID); }

uint8_t fw_flash_stage(FIL *f) {
  static fw_hdr_t hdr;
  if (!slots) return 4;
  UINT got;
  if (f_lseek(f, 0) != FR_OK) return 4;
  uint32_t size = (uint32_t) f_size(f);
  for (job.k = 0; job.k * FW_SECTOR < size; job.k++) {
    uint32_t len = size - job.k * FW_SECTOR < FW_SECTOR ? size - job.k * FW_SECTOR : FW_SECTOR;
    if (f_read(f, sector, len, &got) != FR_OK || got != len) return 4;
    if (job.k == 0) {
      memcpy(&hdr, sector, sizeof(hdr));
      if (!fw_hdr_ok(&hdr, HW_ID) || size != FW_HDR_SIZE + hdr.size) return 2;
    }
    job.len = len;
    if (flash_safe_execute(do_sector, 0, 1000) != PICO_OK || !job.ok) return 4;
    vTaskDelay(1);
    hang_mark(0xF000 | (job.k & 0xFF));   // APP alive (the watchdog of debug=1)
  }
  job.hdr = &hdr;
  int heap = chip_free_heap();
  if (flash_safe_execute(do_end, 0, 1000) != PICO_OK) return 4;
  vTaskDelay(1);
  d_printf("UPDATE: free heap %d after the sectors, %d now", heap, chip_free_heap()); d_println();
  if (!job.ok) return 2;
  d_printf("UPDATE: firmware %.16s staged, %lu bytes", hdr.version, (unsigned long) hdr.size); d_println();
  return 0;
}
