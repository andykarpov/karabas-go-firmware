#include "tca9535.h"
#include "i2c_dev.h"

#define TCA9535_ADDR 0x20
#define TCA9535_REG_INPUT 0x00
#define TCA9535_REG_OUTPUT 0x02
#define TCA9535_REG_CONFIG 0x06 // 1 = input

// the second byte goes to the other port of the pair
static bool write16(uint8_t reg, uint16_t v) {
  uint8_t b[2] = { v & 0xFF, v >> 8 };
  return i2c_dev_write_reg(TCA9535_ADDR, reg, b, 2);
}

bool tca9535_write(uint16_t value) {
  return write16(TCA9535_REG_OUTPUT, value);
}

bool tca9535_direction(uint16_t outputs) {
  return write16(TCA9535_REG_CONFIG, ~outputs);
}

bool tca9535_begin(uint16_t outputs, uint16_t value) {
  return tca9535_write(value) && tca9535_direction(outputs);
}

bool tca9535_read(uint16_t *levels) {
  uint8_t b[2];
  if (!i2c_dev_read_reg(TCA9535_ADDR, TCA9535_REG_INPUT, b, 2)) return false;
  *levels = b[0] | (b[1] << 8);
  return true;
}
