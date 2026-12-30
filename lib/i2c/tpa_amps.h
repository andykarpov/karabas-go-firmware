#pragma once
// The amplifiers of the Karabas Notebook: TPA6130A2 (headphones, 0x60), TPA2016D2 (speakers, 0x58).
// The caller holds the I2C bus lock. Pure C.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// the headphones: vol is register 2 (the mute bits and the gain code); off = software shutdown
bool tpa6130_set(bool on, uint8_t vol);
// the speakers: gain is register 5. All registers are written: the chip forgets them while its SDZ
// pin is low (it does not answer then either). on false: both channels off
bool tpa2016_set(bool on, uint8_t gain);

#ifdef __cplusplus
}
#endif
