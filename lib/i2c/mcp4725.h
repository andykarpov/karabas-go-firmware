#pragma once
// The MCP4725 DAC of the Karabas Notebook (0x61): the brightness of the backlight.
// The caller holds the I2C bus lock. Pure C.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 12 bits; only the DAC register, not the EEPROM of the chip
bool mcp4725_write(uint16_t code);

#ifdef __cplusplus
}
#endif
