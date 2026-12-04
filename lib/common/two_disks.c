#include "two_disks.h"

#include <string.h>

void td_reset(td_state_t *s) {
  memset(s, 0, sizeof(*s));
}

void td_img_changed(td_state_t *s, uint32_t sectors, bool wp) {
  s->img_sectors = sectors;
  s->img_wp = sectors && wp;
  if (s->img_changes++) s->img_latch = true; // not at its first mount since the core was loaded
}

void td_sd2_changed(td_state_t *s, uint32_t sectors) {
  // the card's own sectors end below the service sector
  if (sectors > TD_SVC_LBA - TD_SD2_BASE) sectors = TD_SVC_LBA - TD_SD2_BASE;
  s->sd2_sectors = sectors;
  if (s->sd2_changes++) s->sd2_latch = true; // not when the first card is found
}

td_target_t td_route(const td_state_t *s, uint32_t lba, bool write, uint32_t *local) {
  *local = 0;
  if (lba == TD_SVC_LBA) return write ? TD_FAIL : TD_SVC;
  if (lba < TD_SD2_BASE) {
    if (lba >= s->img_sectors || (write && s->img_latch)) return TD_FAIL;
    *local = lba;
    return TD_IMG;
  }
  lba -= TD_SD2_BASE;
  if (lba >= s->sd2_sectors || (write && s->sd2_latch)) return TD_FAIL;
  *local = lba;
  return TD_SD2;
}

static void put32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t) (v >> 24);
  p[1] = (uint8_t) (v >> 16);
  p[2] = (uint8_t) (v >> 8);
  p[3] = (uint8_t) v;
}

void td_service(td_state_t *s, uint8_t out[512]) {
  memset(out, 0, 512);
  put32(out, TD_MAGIC);
  out[5] = TD_VERSION;
  out[7] = TD_SVC_SIZE;
  put32(out + 8, s->img_sectors);
  put32(out + 12, s->img_changes);
  put32(out + 16, s->sd2_sectors);
  put32(out + 20, s->sd2_changes);
  out[24] = s->img_wp;
  out[25] = s->sd2_wp;
  s->img_latch = s->sd2_latch = false;
}
