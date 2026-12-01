#include <unity.h>
#include "dma_ring.h"

#define RING 16384u
#define KEEP 4096u

void setUp() {}
void tearDown() {}

// the remaining count after n bytes written since the start (the channel reloads every LAP)
static uint32_t rem_after(uint64_t n) {
  uint32_t k = (uint32_t) (n % DMA_RING_LAP);
  return DMA_RING_LAP - k;
}

static void test_simple() {
  dma_ring_t r;
  dma_ring_init(&r, KEEP);
  uint32_t dropped = 0;
  TEST_ASSERT_EQUAL_UINT32(0, dma_ring_update(&r, rem_after(0), &dropped));
  TEST_ASSERT_EQUAL_UINT32(100, dma_ring_update(&r, rem_after(100), &dropped));
  dma_ring_consume(&r, 60);
  TEST_ASSERT_EQUAL_UINT32(40, dma_ring_update(&r, rem_after(100), &dropped));
  TEST_ASSERT_EQUAL_UINT32(60, r.rd & (RING - 1));
  TEST_ASSERT_EQUAL_UINT32(0, dropped);
}

// a stall of exactly one ring: the write address is back where it was, the bytes are not gone
static void test_stall_one_ring() {
  dma_ring_t r;
  dma_ring_init(&r, KEEP);
  uint32_t dropped = 0;
  dma_ring_update(&r, rem_after(500), &dropped);
  dma_ring_consume(&r, 500);
  TEST_ASSERT_EQUAL_UINT32(KEEP, dma_ring_update(&r, rem_after(500 + RING), &dropped));
  TEST_ASSERT_EQUAL_UINT32(RING - KEEP, dropped);
  TEST_ASSERT_EQUAL_UINT32((500 + RING - KEEP) & (RING - 1), r.rd & (RING - 1)); // the newest KEEP
}

// a ring and a little: the old code saw 10 bytes
static void test_stall_laps() {
  dma_ring_t r;
  dma_ring_init(&r, KEEP);
  uint32_t dropped = 0;
  TEST_ASSERT_EQUAL_UINT32(KEEP, dma_ring_update(&r, rem_after(RING + 10), &dropped));
  TEST_ASSERT_EQUAL_UINT32(RING + 10 - KEEP, dropped);
  dma_ring_consume(&r, KEEP);
  TEST_ASSERT_EQUAL_UINT32(KEEP, dma_ring_update(&r, rem_after(5 * RING + 10), &dropped));
  TEST_ASSERT_EQUAL_UINT32(5 * RING + 10 - 2 * KEEP, dropped);
  TEST_ASSERT_EQUAL_UINT32((5 * RING + 10 - KEEP) & (RING - 1), r.rd & (RING - 1));
}

// the reload of the channel: the count reads 0 at the end of a lap, then LAP, then LAP - k
static void test_reload() {
  dma_ring_t r;
  dma_ring_init(&r, KEEP);
  uint32_t dropped = 0;
  dma_ring_update(&r, rem_after((uint64_t) DMA_RING_LAP - 100), NULL);
  r.rd = r.head - 100; // the reader is 100 bytes behind
  TEST_ASSERT_EQUAL_UINT32(200, dma_ring_update(&r, 0, &dropped)); // done, not yet reloaded
  TEST_ASSERT_EQUAL_UINT32(200, dma_ring_update(&r, DMA_RING_LAP, &dropped)); // reloaded
  TEST_ASSERT_EQUAL_UINT32(230, dma_ring_update(&r, DMA_RING_LAP - 30, &dropped));
  // straight over the reload in one look
  dma_ring_t s;
  dma_ring_init(&s, KEEP);
  dma_ring_update(&s, rem_after((uint64_t) DMA_RING_LAP - 50), NULL);
  s.rd = s.head; // all read
  TEST_ASSERT_EQUAL_UINT32(80, dma_ring_update(&s, rem_after((uint64_t) DMA_RING_LAP + 30), NULL));
  // the ring position of the count is the write position (LAP is a multiple of the ring)
  TEST_ASSERT_EQUAL_UINT32(30, s.head & (RING - 1));
  TEST_ASSERT_EQUAL_UINT32(0, dropped);
}

// head and rd wrap at 2^32 (two laps of the channel)
static void test_counter_wrap() {
  dma_ring_t r;
  dma_ring_init(&r, KEEP);
  uint64_t n = 0;
  uint32_t dropped = 0;
  for (int i = 0; i < 5; i++) { // up to 2^32 + 2^30, keeping up close to the end
    n += DMA_RING_LAP / 2 - 64;
    dma_ring_update(&r, rem_after(n), &dropped);
    dma_ring_consume(&r, dma_ring_update(&r, rem_after(n), &dropped));
  }
  n += 1000;
  TEST_ASSERT_EQUAL_UINT32(1000, dma_ring_update(&r, rem_after(n), &dropped));
  TEST_ASSERT_EQUAL_UINT32((uint32_t) (n & (RING - 1)), r.head & (RING - 1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_simple);
  RUN_TEST(test_stall_one_ring);
  RUN_TEST(test_stall_laps);
  RUN_TEST(test_reload);
  RUN_TEST(test_counter_wrap);
  return UNITY_END();
}
