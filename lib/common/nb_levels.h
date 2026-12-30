#pragma once
// The Karabas Notebook (HW_ID 4): the volume and brightness levels as register values, the auto
// repeat of their buttons and the record that keeps the levels in the EEPROM. Pure C.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NB_VOL_MAX 16   // 0 = mute
#define NB_BRI_MIN 1    // the darkest level still shows the picture
#define NB_BRI_MAX 10

typedef struct {
  uint8_t spk;  // the speakers, 0..NB_VOL_MAX
  uint8_t hp;   // the headphones, 0..NB_VOL_MAX
  uint8_t bri;  // the backlight, NB_BRI_MIN..NB_BRI_MAX
} nb_levels_t;

void nb_levels_default(nb_levels_t *l);
// one step of a level (d = 1 / -1); false at the end of its range
bool nb_level_step(uint8_t *level, int d, uint8_t min, uint8_t max);

// TPA6130A2 register 2: both mute bits at level 0, else the audio taper up to -0.3 dB
uint8_t nb_hp_reg(uint8_t level);
// TPA2016D2 register 5: the fixed gain, -28..+6 dB, 6 bits two's complement (level 0 is a mute by
// the enable bits of register 1, not by the gain)
uint8_t nb_spk_gain_reg(uint8_t level);
// MCP4725 code: 0 = full light, 2.8 V (of 3.3 V) = dark
uint16_t nb_dac_code(uint8_t level);

// a button polled every 20 ms: true for each step (the press after a debounce, then the repeat)
typedef struct {
  uint8_t polls; // the polls it is down
} nb_button_t;
bool nb_button_poll(nb_button_t *b, bool down);

// the record in the EEPROM
#define NB_RECORD_SIZE 6
void nb_record_pack(const nb_levels_t *l, uint8_t rec[NB_RECORD_SIZE]);
// false (l untouched) when the record is not valid
bool nb_record_parse(const uint8_t rec[NB_RECORD_SIZE], nb_levels_t *l);

#ifdef __cplusplus
}
#endif
