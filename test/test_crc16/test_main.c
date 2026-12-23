#include <unity.h>
#include <string.h>
#include "crc16.h"

void setUp() {}
void tearDown() {}

static void test_check_value() {
  TEST_ASSERT_EQUAL_HEX16(0x31C3, kg_crc16_update(0, (const uint8_t *) "123456789", 9)); // CRC-16/XMODEM
}

static void test_sd_block_of_ff() {
  uint8_t b[512];
  memset(b, 0xFF, sizeof(b));
  TEST_ASSERT_EQUAL_HEX16(0x7FA1, kg_crc16_update(0, b, sizeof(b))); // the example of the SD specification
}

static void test_chunked_equals_whole() {
  uint8_t b[512];
  for (int i = 0; i < 512; i++) b[i] = (uint8_t) (i * 13 + 5);
  uint16_t c = kg_crc16_update(0, b, 100);
  TEST_ASSERT_EQUAL_HEX16(kg_crc16_update(0, b, 512), kg_crc16_update(c, b + 100, 412));
}

static void test_command_crc7() {
  // the examples of the SD specification, and the known last bytes of CMD0 and CMD8
  static const uint8_t cmd0[5] = { 0x40, 0, 0, 0, 0 }, cmd17[5] = { 0x51, 0, 0, 0, 0 }, cmd8[5] = { 0x48, 0, 0, 1, 0xAA };
  TEST_ASSERT_EQUAL_HEX8(0x95, kg_sd_crc7(cmd0, 5));
  TEST_ASSERT_EQUAL_HEX8(0x55, kg_sd_crc7(cmd17, 5));
  TEST_ASSERT_EQUAL_HEX8(0x87, kg_sd_crc7(cmd8, 5));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_check_value);
  RUN_TEST(test_sd_block_of_ff);
  RUN_TEST(test_chunked_equals_whole);
  RUN_TEST(test_command_crc7);
  return UNITY_END();
}
