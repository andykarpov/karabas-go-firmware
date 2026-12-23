#include "crc16.h"
#include <stdbool.h>

static uint16_t crc_table[256]; // in RAM: faster than from the flash
static bool crc_table_ready = false;

static void crc_table_init() {
  for (unsigned i = 0; i < 256; i++) {
    uint16_t c = (uint16_t) (i << 8);
    for (int k = 0; k < 8; k++) c = (uint16_t) ((c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1);
    crc_table[i] = c;
  }
  crc_table_ready = true;
}

uint16_t kg_crc16_update(uint16_t crc, const uint8_t *buf, size_t len) {
  if (!crc_table_ready) crc_table_init();
  uint32_t c = crc;
  for (const uint8_t *end = buf + len; buf < end; buf++) c = ((c << 8) & 0xFFFF) ^ crc_table[(c >> 8) ^ *buf];
  return (uint16_t) c;
}

uint8_t kg_sd_crc7(const uint8_t *buf, size_t len) {
  uint8_t c = 0; // the CRC in the bits 7..1
  while (len--) {
    c ^= *buf++;
    for (int k = 0; k < 8; k++) c = (uint8_t) ((c & 0x80) ? (c << 1) ^ (0x09 << 1) : c << 1);
  }
  return c | 1;
}
