#include "nb_levels.h"
#include "crc16.h"

#define HP_CODE_MAX 52       // -0.3 dB
#define SPK_GAIN_MIN (-28)
#define SPK_GAIN_MAX 6
#define DAC_DARK 3475        // 2.8 V of 3.3 V, 12 bits

#define DEBOUNCE_POLLS 2     // 40 ms
#define REPEAT_DELAY_POLLS 22 // 440 ms
#define REPEAT_POLLS 5       // 100 ms

#define RECORD_MAGIC 0xA4

void nb_levels_default(nb_levels_t *l) {
  l->spk = 8;
  l->hp = 6;
  l->bri = 7;
}

bool nb_level_step(uint8_t *level, int d, uint8_t min, uint8_t max) {
  int v = *level + d;
  if (v < min || v > max) return false;
  *level = (uint8_t) v;
  return true;
}

uint8_t nb_hp_reg(uint8_t level) {
  if (level == 0) return 0xC0;
  if (level > NB_VOL_MAX) level = NB_VOL_MAX;
  return (uint8_t) (level * HP_CODE_MAX / NB_VOL_MAX);
}

uint8_t nb_spk_gain_reg(uint8_t level) {
  if (level < 1) level = 1;
  if (level > NB_VOL_MAX) level = NB_VOL_MAX;
  int gain = SPK_GAIN_MIN + (level - 1) * (SPK_GAIN_MAX - SPK_GAIN_MIN) / (NB_VOL_MAX - 1);
  return (uint8_t) gain & 0x3F;
}

uint16_t nb_dac_code(uint8_t level) {
  // the LED current in percent: even steps for the eye
  static const uint8_t pct[NB_BRI_MAX] = { 5, 8, 12, 18, 26, 36, 48, 63, 80, 100 };
  if (level < NB_BRI_MIN) level = NB_BRI_MIN;
  if (level > NB_BRI_MAX) level = NB_BRI_MAX;
  return (uint16_t) (DAC_DARK * (100 - pct[level - 1]) / 100);
}

bool nb_button_poll(nb_button_t *b, bool down) {
  if (!down) { b->polls = 0; return false; }
  b->polls++;
  if (b->polls == DEBOUNCE_POLLS) return true;
  if (b->polls < DEBOUNCE_POLLS + REPEAT_DELAY_POLLS) return false;
  b->polls -= REPEAT_POLLS; // the next step in REPEAT_POLLS
  return true;
}

void nb_record_pack(const nb_levels_t *l, uint8_t rec[NB_RECORD_SIZE]) {
  rec[0] = RECORD_MAGIC;
  rec[1] = l->spk;
  rec[2] = l->hp;
  rec[3] = l->bri;
  uint16_t crc = kg_crc16_update(0, rec, 4);
  rec[4] = crc >> 8;
  rec[5] = crc & 0xFF;
}

bool nb_record_parse(const uint8_t rec[NB_RECORD_SIZE], nb_levels_t *l) {
  uint16_t crc = kg_crc16_update(0, rec, 4);
  if (rec[0] != RECORD_MAGIC || rec[4] != crc >> 8 || rec[5] != (crc & 0xFF)) return false;
  if (rec[1] > NB_VOL_MAX || rec[2] > NB_VOL_MAX || rec[3] < NB_BRI_MIN || rec[3] > NB_BRI_MAX) return false;
  l->spk = rec[1];
  l->hp = rec[2];
  l->bri = rec[3];
  return true;
}
