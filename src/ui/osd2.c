#include "main.h"
#include "ui/osd2.h"

u8g2_t osd2;

static uint8_t buf[OSD2_W * OSD2_H / 8];   // the frame buffer of u8g2 (page layout)
#define OSD2_TILES (OSD2_W * OSD2_H / 64)
// what the core has: a 32-bit hash per tile of 8 bytes (2 KB instead of a copy of 4 KB; a tile
// whose new bytes hash as the old ones, 1 in 4e9, would stay until it changes again)
static uint32_t sent[OSD2_TILES];
static bool started = false;

static const u8x8_display_info_t info = {
  .tile_width = OSD2_W / 8, .tile_height = OSD2_H / 8, .pixel_width = OSD2_W, .pixel_height = OSD2_H,
};

// u8g2 calls these only for a real display: the buffer goes out in osd2_flush()
static uint8_t display_cb(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr) {
  (void) arg_int; (void) arg_ptr;
  if (msg == U8X8_MSG_DISPLAY_SETUP_MEMORY) u8x8_d_helper_display_setup_memory(u8x8, &info);
  return 1;
}

static uint8_t dummy_cb(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr) {
  (void) u8x8; (void) msg; (void) arg_int; (void) arg_ptr;
  return 1;
}

void osd2_begin(void) {
  if (started) return;
  u8g2_SetupDisplay(&osd2, display_cb, u8x8_cad_empty, dummy_cb, dummy_cb);
  u8g2_SetupBuffer(&osd2, buf, OSD2_H / 8, u8g2_ll_hvline_vertical_top_lsb, U8G2_R0);
  u8x8_InitDisplay(u8g2_GetU8x8(&osd2));
  u8g2_ClearBuffer(&osd2);
  started = true;
}

// murmur3 fmix32: a bijection that spreads every input bit
static uint32_t mix(uint32_t h) {
  h ^= h >> 16; h *= 0x85ebca6bu;
  h ^= h >> 13; h *= 0xc2b2ae35u;
  h ^= h >> 16;
  return h;
}

static uint32_t tile_hash(const uint8_t *t) {
  uint32_t w0, w1;
  memcpy(&w0, t, 4);
  memcpy(&w1, t + 4, 4);
  return mix(mix(w0 + 0x9e3779b9u) ^ w1);
}

bool osd2_active(void) {
  return started && link_osd2();
}

void osd2_core_loaded(void) {
  osd2_begin();
  static const uint8_t zero[8];
  uint32_t h = tile_hash(zero); // the bitmap of a core starts at 0
  for (uint16_t t = 0; t < OSD2_TILES; t++) sent[t] = h;
}

void osd2_flush(void) {
  if (!osd2_active()) return;
  // runs of changed tiles (8 bytes each), one write per run
  uint16_t t = 0;
  while (t < OSD2_TILES) {
    uint32_t h = tile_hash(buf + t * 8);
    if (h == sent[t]) { t++; continue; }
    uint16_t start = t;
    do {
      sent[t++] = h;
      if (t < OSD2_TILES) h = tile_hash(buf + t * 8);
    } while (t < OSD2_TILES && h != sent[t]);
    link_osd2_write(start, buf + start * 8, (t - start) * 8);
  }
}

void osd2_show(bool on) {
  link_osd2_enable(on);
}

void osd2_popup(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t place, bool zoom) {
  link_osd2_popup(x, y, w, h, place, zoom);
}
