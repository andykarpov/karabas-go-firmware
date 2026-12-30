#include "mcp4725.h"
#include "i2c_dev.h"

#define MCP4725_ADDR 0x61

bool mcp4725_write(uint16_t code) {
  uint8_t b[2] = { (code >> 8) & 0x0F, code & 0xFF }; // the fast mode command, normal power
  return i2c_dev_write(MCP4725_ADDR, b, 2);
}
