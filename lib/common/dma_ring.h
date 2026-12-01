#pragma once

// The read side of a DMA ring: a DMA channel writes a ring buffer for ever (the write address wraps
// in hardware, a chained channel starts it again with the same count after every lap), the reader
// takes the bytes in a loop of its own. The bytes written are counted from the remaining transfer
// count of the channel, not from the write address: the address alone cannot tell a whole lap of
// the ring from no bytes at all. The count of a lap (DMA_RING_LAP) is a multiple of every ring
// size, so the ring position of the count is the write position. Pure C, no pico-sdk.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DMA_RING_LAP (1u << 31) // the transfer count of the channel, reloaded after every lap

typedef struct {
  uint32_t keep;     // at most this many bytes wait for the reader, the older ones are dropped
  uint32_t last_rem; // the remaining count of the last look
  uint32_t head;     // the bytes written (free running)
  uint32_t rd;       // the bytes taken or dropped (free running); the ring index is rd & mask
} dma_ring_t;

void dma_ring_init(dma_ring_t *r, uint32_t keep);
// rem: the remaining transfer count of the channel now. Returns the bytes that wait (at most
// keep); the bytes dropped now for the keep limit are added to *dropped (if not NULL).
uint32_t dma_ring_update(dma_ring_t *r, uint32_t rem, uint32_t *dropped);
void dma_ring_consume(dma_ring_t *r, uint32_t n);

#ifdef __cplusplus
}
#endif
