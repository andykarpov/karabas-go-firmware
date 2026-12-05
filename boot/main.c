// The bootloader of the two firmware slots (lib/common/fw_slots.h): at the start of the flash
// with the boot2 of the bootrom, never written by an update (BOOTSEL / kgff only). An update
// waiting in slot B is copied into slot A, then the program of A is started as boot2 starts a
// program: VTOR, the stack, the reset vector. Neither A nor B: the bootrom's USB drive (BOOTSEL).
//
// It runs on the ROSC: the clocks, the XOSC (slow on some boards) and the PLLs are left to the
// program (the runtime_init_* below), nothing of the chip is set up here but
// the flash calls; no interrupt is enabled. The watchdog scratch registers (the requests of the
// firmware across a reboot, src/storage/msc.c, src/diag/hang_diag.c) are not touched.
#include "pico.h"
#include "hardware/flash.h"
#include "hardware/structs/scb.h"
#include "hardware/structs/watchdog.h"
#include "hardware/regs/watchdog.h"
#include "pico/bootrom.h"
#include "fw_slots.h"

// flash_range_erase / _program hard_assert the end of a range against PICO_FLASH_SIZE_BYTES
#if !defined(PICO_FLASH_SIZE_BYTES) || PICO_FLASH_SIZE_BYTES < FW_FLASH_SIZE
#error "PICO_FLASH_SIZE_BYTES of the bootloader must cover the slots (CMakeLists.txt kg_boot)"
#endif

static const uint8_t *f_read(uint32_t ofs) { return (const uint8_t *) (XIP_BASE + ofs); }
static void f_erase(uint32_t ofs, uint32_t len) { flash_range_erase(ofs, len); }
static void f_program(uint32_t ofs, const uint8_t *data, uint32_t len) { flash_range_program(ofs, data, len); }
static uint8_t buf[FW_SECTOR];
static const fw_flash_ops_t ops = { f_read, f_erase, f_program, buf };

static void __attribute__((noreturn)) start(uint32_t vectors) {
  const uint32_t *v = (const uint32_t *) vectors;
  scb_hw->vtor = vectors;
  __asm volatile("msr msp, %0\n bx %1\n" : : "r"(v[0]), "r"(v[1]));
  __builtin_unreachable();
}

// The chip left as the bootrom leaves it, the program sets it up: no resets of the peripherals
// (the SDK waits for blocks whose clocks would not run on the ROSC), no clocks (the ROSC), no USB
// PHY, no pads. Only the flash calls are used here.
void runtime_init_early_resets(void) {}
void runtime_init_usb_power_down(void) {}
void runtime_init_clocks(void) {}
void runtime_init_post_clock_resets(void) {}
void runtime_init_rp2040_gpio_ie_disable(void) {}

int main(void) {
  // the watchdog of the firmware (diag/hang_diag, 1.5 s) may still run after its reboot: a copy
  // takes seconds on the ROSC (the program enables it again; the scratch registers stay)
  hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
  if (fw_boot(&ops)) start(FW_LINK_ADDR);
  reset_usb_boot(0, 0);
  for (;;) {}
}
