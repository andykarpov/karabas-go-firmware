#include "dma_ring.h"

void dma_ring_init(dma_ring_t *r, uint32_t keep) {
  r->keep = keep;
  r->last_rem = DMA_RING_LAP;
  r->head = r->rd = 0;
}

uint32_t dma_ring_update(dma_ring_t *r, uint32_t rem, uint32_t *dropped) {
  // a reload between two looks: the count went from last_rem down to 0, then from LAP to rem;
  // the mask makes it one sum (and a count read as 0 or LAP at the reload is the same place)
  r->head += (r->last_rem - rem) & (DMA_RING_LAP - 1);
  r->last_rem = rem;
  uint32_t used = r->head - r->rd;
  if (used > r->keep) {
    if (dropped) *dropped += used - r->keep;
    r->rd = r->head - r->keep;
    used = r->keep;
  }
  return used;
}

void dma_ring_consume(dma_ring_t *r, uint32_t n) {
  r->rd += n;
}
