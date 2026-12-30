#include <unity.h>
#include "nb_levels.h"

void setUp() {}
void tearDown() {}

static int gain_db(uint8_t reg) { return reg & 0x20 ? (int) reg - 64 : reg; }

static void test_headphones() {
  TEST_ASSERT_EQUAL_HEX8(0xC0, nb_hp_reg(0));           // both channels muted
  TEST_ASSERT_EQUAL_HEX8(0x34, nb_hp_reg(NB_VOL_MAX));  // -0.3 dB, never a gain
  for (int l = 1; l <= NB_VOL_MAX; l++) {
    TEST_ASSERT_EQUAL_HEX8(0, nb_hp_reg(l) & 0xC0);
    if (l > 1) TEST_ASSERT_GREATER_THAN(nb_hp_reg(l - 1), nb_hp_reg(l));
  }
  TEST_ASSERT_EQUAL_HEX8(0x34, nb_hp_reg(255));
}

static void test_speakers() {
  TEST_ASSERT_EQUAL_HEX8(0x24, nb_spk_gain_reg(1));           // -28 dB: 100100 in the datasheet
  TEST_ASSERT_EQUAL_HEX8(0x06, nb_spk_gain_reg(NB_VOL_MAX));  // +6 dB, the default of the chip
  for (int l = 2; l <= NB_VOL_MAX; l++)
    TEST_ASSERT_GREATER_THAN(gain_db(nb_spk_gain_reg(l - 1)), gain_db(nb_spk_gain_reg(l)));
  TEST_ASSERT_EQUAL_HEX8(0x24, nb_spk_gain_reg(0));
}

static void test_brightness() {
  TEST_ASSERT_EQUAL(0, nb_dac_code(NB_BRI_MAX));      // 0 V: full light
  TEST_ASSERT_LESS_THAN(3475, nb_dac_code(NB_BRI_MIN)); // never dark
  for (int l = NB_BRI_MIN + 1; l <= NB_BRI_MAX; l++)
    TEST_ASSERT_LESS_THAN(nb_dac_code(l - 1), nb_dac_code(l));
  TEST_ASSERT_EQUAL(nb_dac_code(NB_BRI_MIN), nb_dac_code(0));
}

static void test_step() {
  uint8_t v = 15;
  TEST_ASSERT_TRUE(nb_level_step(&v, 1, 0, NB_VOL_MAX));
  TEST_ASSERT_FALSE(nb_level_step(&v, 1, 0, NB_VOL_MAX));
  TEST_ASSERT_EQUAL(16, v);
  v = 1;
  TEST_ASSERT_FALSE(nb_level_step(&v, -1, NB_BRI_MIN, NB_BRI_MAX));
  TEST_ASSERT_TRUE(nb_level_step(&v, -1, 0, NB_VOL_MAX));
  TEST_ASSERT_FALSE(nb_level_step(&v, -1, 0, NB_VOL_MAX));
  TEST_ASSERT_EQUAL(0, v);
}

static int steps(nb_button_t *b, int polls) {
  int n = 0;
  while (polls--) n += nb_button_poll(b, true);
  return n;
}

static void test_button() {
  nb_button_t b = { 0 };
  TEST_ASSERT_FALSE(nb_button_poll(&b, true));   // a glitch of one poll
  TEST_ASSERT_FALSE(nb_button_poll(&b, false));
  TEST_ASSERT_EQUAL(1, steps(&b, 20));           // a short press: one step
  nb_button_poll(&b, false);
  TEST_ASSERT_EQUAL(1, steps(&b, 23));
  TEST_ASSERT_EQUAL(1, steps(&b, 1));            // the repeat starts
  TEST_ASSERT_EQUAL(10, steps(&b, 50));          // 10 steps a second
  TEST_ASSERT_EQUAL(200, steps(&b, 1000));       // the counter does not wrap
}

static void test_record() {
  nb_levels_t l = { 3, 16, 1 }, r;
  uint8_t rec[NB_RECORD_SIZE];
  nb_record_pack(&l, rec);
  TEST_ASSERT_TRUE(nb_record_parse(rec, &r));
  TEST_ASSERT_EQUAL_MEMORY(&l, &r, sizeof(l));
  rec[2] ^= 1;                                   // a write cut in the middle
  TEST_ASSERT_FALSE(nb_record_parse(rec, &r));
  l.bri = 0;                                     // out of range with a good sum
  nb_record_pack(&l, rec);
  TEST_ASSERT_FALSE(nb_record_parse(rec, &r));
  for (int i = 0; i < NB_RECORD_SIZE; i++) rec[i] = 0xFF; // a new chip
  TEST_ASSERT_FALSE(nb_record_parse(rec, &r));
  for (int i = 0; i < NB_RECORD_SIZE; i++) rec[i] = 0;
  TEST_ASSERT_FALSE(nb_record_parse(rec, &r));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_headphones);
  RUN_TEST(test_speakers);
  RUN_TEST(test_brightness);
  RUN_TEST(test_step);
  RUN_TEST(test_button);
  RUN_TEST(test_record);
  return UNITY_END();
}
