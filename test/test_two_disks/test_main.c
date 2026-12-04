#include <unity.h>
#include <string.h>
#include "two_disks.h"

void setUp() {}
void tearDown() {}

static td_state_t s;
static uint8_t svc[512];

static td_target_t rd(uint32_t lba, uint32_t *local) { return td_route(&s, lba, false, local); }
static td_target_t wr(uint32_t lba, uint32_t *local) { return td_route(&s, lba, true, local); }

static void test_routes() {
  uint32_t l;
  td_reset(&s);
  TEST_ASSERT_EQUAL(TD_FAIL, rd(0, &l));               // no image
  TEST_ASSERT_EQUAL(TD_FAIL, rd(TD_SD2_BASE, &l));     // no card
  TEST_ASSERT_EQUAL(TD_SVC, rd(TD_SVC_LBA, &l));       // the service sector is always there
  TEST_ASSERT_EQUAL(TD_FAIL, wr(TD_SVC_LBA, &l));      // read only
  TEST_ASSERT_EQUAL(TD_FAIL, rd(0xFFFFFFFFu, &l));
  td_img_changed(&s, 1000, false);
  td_sd2_changed(&s, 5000);
  TEST_ASSERT_EQUAL(TD_IMG, rd(999, &l));
  TEST_ASSERT_EQUAL_UINT32(999, l);
  TEST_ASSERT_EQUAL(TD_FAIL, rd(1000, &l));            // past the image
  TEST_ASSERT_EQUAL(TD_FAIL, rd(TD_SD2_BASE - 1, &l));
  TEST_ASSERT_EQUAL(TD_SD2, wr(TD_SD2_BASE + 4999, &l));
  TEST_ASSERT_EQUAL_UINT32(4999, l);
  TEST_ASSERT_EQUAL(TD_FAIL, rd(TD_SD2_BASE + 5000, &l)); // past the card
}

static void test_big_media() {
  uint32_t l;
  td_reset(&s);
  td_img_changed(&s, 0xFFFFFFFFu, false);              // an image of 2 TB: only its first half is reached
  TEST_ASSERT_EQUAL(TD_IMG, rd(TD_SD2_BASE - 1, &l));
  td_sd2_changed(&s, 0xFFFFFFFFu);                     // the card's sectors end below the service sector
  TEST_ASSERT_EQUAL_UINT32(TD_SVC_LBA - TD_SD2_BASE, s.sd2_sectors);
  TEST_ASSERT_EQUAL(TD_SD2, rd(TD_SVC_LBA - 1, &l));
  TEST_ASSERT_EQUAL(TD_SVC, rd(TD_SVC_LBA, &l));
}

// the latch, as the emulator of the core has it (o3sd2): set by every change but the first mount of
// the image / the first card found since the core was loaded, per medium, writes only, lifted by a
// read of the service sector
static void test_latch() {
  uint32_t l;
  td_reset(&s);
  td_img_changed(&s, 100, false);                      // the first mount, the first card: no latch
  td_sd2_changed(&s, 100);
  TEST_ASSERT_EQUAL(TD_IMG, wr(5, &l));                // software that never reads the service sector writes
  TEST_ASSERT_EQUAL(TD_SD2, wr(TD_SD2_BASE + 5, &l));
  td_img_changed(&s, 200, false);                      // a change, the service sector never read: latched
  TEST_ASSERT_EQUAL(TD_FAIL, wr(5, &l));               // (the 2026-12-04 bench: an old program wrote its FAT on the new image)
  TEST_ASSERT_EQUAL(TD_IMG, rd(5, &l));                // reads go on
  TEST_ASSERT_EQUAL(TD_SD2, wr(TD_SD2_BASE + 5, &l));  // the other medium is not latched
  td_service(&s, svc);
  TEST_ASSERT_EQUAL(TD_IMG, wr(5, &l));
  td_img_changed(&s, 300, false);
  TEST_ASSERT_EQUAL(TD_FAIL, wr(5, &l));
  td_service(&s, svc);
  TEST_ASSERT_EQUAL(TD_IMG, wr(5, &l));
  td_sd2_changed(&s, 0);                               // the card is gone, then back
  td_sd2_changed(&s, 100);
  TEST_ASSERT_EQUAL(TD_FAIL, wr(TD_SD2_BASE + 5, &l));
  TEST_ASSERT_EQUAL(TD_IMG, wr(5, &l));
  td_service(&s, svc);
  TEST_ASSERT_EQUAL(TD_SD2, wr(TD_SD2_BASE + 5, &l));
  td_img_changed(&s, 0, false);                        // an eject latches too
  td_img_changed(&s, 300, false);
  TEST_ASSERT_EQUAL(TD_FAIL, wr(5, &l));
  td_reset(&s);                                        // a core load forgets all
  td_img_changed(&s, 300, false);
  TEST_ASSERT_EQUAL(TD_IMG, wr(5, &l));
  td_reset(&s);                                        // no card at the load, one found later: its first, no latch
  td_img_changed(&s, 300, false);
  td_sd2_changed(&s, 100);
  TEST_ASSERT_EQUAL(TD_SD2, wr(TD_SD2_BASE + 5, &l));
}

// the bytes, the same as sdk/os/include/os/sd2svc.h of the core and its emulator
static void test_service_bytes() {
  td_reset(&s);
  td_img_changed(&s, 0x00010000, true);
  td_img_changed(&s, 0x00010000, true);
  td_img_changed(&s, 0x00010000, true);
  td_sd2_changed(&s, 0x01DC0000);
  td_sd2_changed(&s, 0x01DC0000);
  static const uint8_t want[26] = {
    'M', 'V', 'D', '2', 0, 1, 0, 26,
    0x00, 0x01, 0x00, 0x00, 0, 0, 0, 3,
    0x01, 0xDC, 0x00, 0x00, 0, 0, 0, 2,
    1, 0,
  };
  memset(svc, 0xAA, sizeof(svc));
  td_service(&s, svc);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want, svc, sizeof(want));
  for (int i = sizeof(want); i < 512; i++) TEST_ASSERT_EQUAL_HEX8(0, svc[i]);
  td_img_changed(&s, 0, true);                         // no image: not write protected
  td_service(&s, svc);
  TEST_ASSERT_EQUAL_HEX8(0, svc[24]);
  TEST_ASSERT_EQUAL_HEX8(4, svc[15]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_routes);
  RUN_TEST(test_big_media);
  RUN_TEST(test_latch);
  RUN_TEST(test_service_bytes);
  return UNITY_END();
}
