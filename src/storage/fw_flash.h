#pragma once
// The firmware's side of the two flash slots (lib/common/fw_slots.h): the image of a new firmware,
// downloaded by the boot menu onto the card (RPC UPDATE FW_BEGIN / WRITE), staged into slot B
// (FW_APPLY); the bootloader (boot/) copies it into slot A at the next start.
#include <stdbool.h>
#include <stdint.h>
#include "ff.h"

// in main() before the scheduler: the flash asked its size (JEDEC id)
void fw_flash_init(void);
// the flash has the room of the slots: the boot menu may offer the firmware update (SYS INFO)
bool fw_flash_slots(void);
// the image in f (opened, at any position) into slot B; 0 staged, else the RPC status
// (2 not an image of this board, 4 a read / flash error)
uint8_t fw_flash_stage(FIL *f);
// core 1, every turn of the USB loop (in RAM): parked while fw_flash_stage writes the flash
void fw_flash_core1_tick(void);
