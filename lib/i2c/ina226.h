#pragma once
// The INA226 battery monitor of the Karabas Notebook (0x40), 10 mOhm shunt.
// The caller holds the I2C bus lock. Pure C.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// the voltage of the battery and its current (positive: out of the battery); the chip measures all the
// time after power on
bool ina226_read(int *mv, int *ma);

#ifdef __cplusplus
}
#endif
