#pragma once
// The 24C08 EEPROM next to the RTC (0x50..0x53): 1024 bytes, the upper address bits in the
// device address. Byte reads and writes as the SparkFun library did them: a write only when
// the byte differs, and before every access the chip is polled until its last write cycle
// is over. The caller holds the I2C bus lock. Pure C.
//
// EEPROM24_ADDR16 (the build of the Karabas Notebook): a 24LC256 instead, 32 KB, two address
// bytes, one device address.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// the cores: banks 0..3 of 256 bytes through the RTC registers (lib/rtc/rtc.c), 0x0000..0x03FF
#define EEPROM24_CORE_BANKS 4
#define EEPROM24_CORE_SIZE (EEPROM24_CORE_BANKS * 256)

#ifdef EEPROM24_ADDR16
#define EEPROM24_SIZE 32768
// the last 256 bytes, 0x7F00..0x7FFF, are the firmware's own: no core reads or writes them
#define EEPROM24_FW_BASE (EEPROM24_SIZE - 256)
#else
#define EEPROM24_SIZE 1024
#endif

bool eeprom24_present(void);
uint8_t eeprom24_read(uint16_t addr);  // 0xFF on an error
bool eeprom24_write(uint16_t addr, uint8_t val);

#ifdef __cplusplus
}
#endif
