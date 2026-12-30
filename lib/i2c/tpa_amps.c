#include "tpa_amps.h"
#include "i2c_dev.h"

#define TPA6130_ADDR 0x60
#define TPA6130_REG_CONTROL 0x01
#define TPA6130_ON 0xC0  // both channels, stereo
#define TPA6130_SWS 0x01

#define TPA2016_ADDR 0x58
#define TPA2016_REG_CONTROL 0x01
#define TPA2016_REG_ATTACK 0x02
#define TPA2016_ON 0xC3  // both channels, the noise gate (bit 1 reads as 1)
#define TPA2016_OFF 0x03

bool tpa6130_set(bool on, uint8_t vol) {
  uint8_t r[2] = { on ? TPA6130_ON : TPA6130_SWS, on ? vol : 0xC0 };
  return i2c_dev_write_reg(TPA6130_ADDR, TPA6130_REG_CONTROL, r, 2);
}

bool tpa2016_set(bool on, uint8_t gain) {
  // attack, release, hold, limiter (6.5 dBV, noise gate 4 mV) as after power on. Compression 2:1, the
  // least one with which the gain goes below 0 dB; the most gain 18 dB, the least there is
  uint8_t r[6] = { 0x05, 0x0B, 0x00, gain, 0x3A, 0x01 };
  uint8_t c = on ? TPA2016_ON : TPA2016_OFF;
  // off first, on last: no sound at the gain of the chip's own default
  if (!on && !i2c_dev_write_reg(TPA2016_ADDR, TPA2016_REG_CONTROL, &c, 1)) return false;
  if (!i2c_dev_write_reg(TPA2016_ADDR, TPA2016_REG_ATTACK, r, sizeof(r))) return false;
  return !on || i2c_dev_write_reg(TPA2016_ADDR, TPA2016_REG_CONTROL, &c, 1);
}
