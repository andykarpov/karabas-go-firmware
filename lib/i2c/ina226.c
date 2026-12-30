#include "ina226.h"
#include "i2c_dev.h"

#define INA226_ADDR 0x40
#define INA226_REG_SHUNT 0x01 // 2.5 uV
#define INA226_REG_BUS 0x02   // 1.25 mV

static bool read16(uint8_t reg, uint16_t *v) {
  uint8_t b[2];
  if (!i2c_dev_read_reg(INA226_ADDR, reg, b, 2)) return false;
  *v = (b[0] << 8) | b[1];
  return true;
}

bool ina226_read(int *mv, int *ma) {
  uint16_t shunt, bus;
  if (!read16(INA226_REG_SHUNT, &shunt) || !read16(INA226_REG_BUS, &bus)) return false;
  *mv = bus * 5 / 4;
  *ma = (int16_t) shunt / 4; // 2.5 uV on 10 mOhm = 0.25 mA
  return true;
}
