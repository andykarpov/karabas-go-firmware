#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// I2C bus lock (recursive). The bus is shared by the MATRIX and OLED tasks
// (LED matrix, OLED) and APP (RTC + EEPROM, matrix commands from the fpga, Go io extender).
// Lock order: the SPI bus lock may be held when taking this one, never the other way round:
// release the I2C lock before calling spi_send().

void i2c_bus_init();                    // create the lock (before the tasks start)
void i2c_bus_lock(void);     // also used by lib/rtc
void i2c_bus_unlock(void);
// before a reboot of the MCU: takes the lock for good (100 ms at most), so no transfer is cut
// by the reset; a device cut off in the middle of one would hold the bus low until a power cycle.
// Nothing from an IRQ or before the scheduler runs.
void i2c_bus_quiesce(void);

#ifdef __cplusplus
}
#endif
