#pragma once
// The I2C bus of the board on the pico-sdk (hardware_i2c), blocking transfers with a timeout.
// All devices are fast-mode (400 kHz). The caller holds the I2C bus lock (i2c_bus_lock(),
// src/periph/i2c_bus) around a transfer. Pure C.
//
// A stuck bus is recovered: at the start (a device cut off in the middle of a transfer by a
// reboot of the MCU holds SDA low: only a power cycle resets it) and after a transfer that
// timed out or found SDA held low: the block is reset, up to 9 clocks on SCL and a STOP (the
// bus clear of the I2C specification).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t errors;      // transfers that failed (not counting the probes)
  uint32_t timeouts;    // of them: timed out
  uint32_t recoveries;  // bus resets while running
  uint32_t stuck;       // bus clears that did not free the bus
  bool at_start;        // the bus was held low at the start
  int8_t at_start_clocks; // the clocks that freed it then, -1 not freed
} i2c_dev_stats_t;

typedef void (*i2c_dev_log_t)(const char *msg);

// the block (i2c0 / i2c1) follows the pins; the bus is cleared first if a device holds it
void i2c_dev_begin(unsigned sda, unsigned scl, uint32_t hz);
// a line of the log for each bus reset while running (called with the bus lock held)
void i2c_dev_set_log(i2c_dev_log_t log);
void i2c_dev_get_stats(i2c_dev_stats_t *s);
// the levels of the lines now
void i2c_dev_lines(bool *sda, bool *scl);

// a test of the recovery: a register read cut in the middle as a reset of the MCU cuts it
// (by hand on the pins: the first byte acked, SCL let go): true if the device holds SDA low now. The bus
// stays so until the next transfer recovers it (or the next start, after a reboot).
bool i2c_dev_cut_read(uint8_t addr, uint8_t reg);

// a device answers its address (a one byte read: the pico-sdk has no address-only transfer)
bool i2c_dev_probe(uint8_t addr);
bool i2c_dev_write(uint8_t addr, const uint8_t *data, size_t len);
bool i2c_dev_read(uint8_t addr, uint8_t *data, size_t len);
// reg, then data in one write (len <= 31)
bool i2c_dev_write_reg(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len);
// reg, a repeated start, then len bytes
bool i2c_dev_read_reg(uint8_t addr, uint8_t reg, uint8_t *data, size_t len);
// as i2c_dev_write / i2c_dev_read_reg (one byte), for finding a device: a device that is not
// there does not count as an error
bool i2c_dev_probe_write(uint8_t addr, const uint8_t *data, size_t len);
bool i2c_dev_probe_reg(uint8_t addr, uint8_t reg, uint8_t *data);

#ifdef __cplusplus
}
#endif
