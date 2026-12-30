#pragma once
// The TCA9535 16-bit I/O expander of the Karabas Notebook (0x20). Port 0 is the low byte.
// The caller holds the I2C bus lock. Pure C.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// the pins of the outputs mask become outputs at the levels of value, the rest inputs. The levels go
// first: after power on the output latch is all ones
bool tca9535_begin(uint16_t outputs, uint16_t value);
bool tca9535_write(uint16_t value);        // the output latch
bool tca9535_direction(uint16_t outputs);  // bit n set: pin n is an output
bool tca9535_read(uint16_t *levels);       // the levels of the pins; false on an error

#ifdef __cplusplus
}
#endif
