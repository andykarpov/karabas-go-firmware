#include <unity.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "crc32.h"
#include "fw_slots.h"

// the flash up to the end of slot B (inside the 2 MB of a 25Q16, test_layout), a NOR flash: erase sets 0xFF, program clears bits only. A power
// cut after `budget` erases / programs: the op it hits is done in part (half of it), then longjmp.
#define FLASH_END (FW_SLOT_B + FW_SLOT_SIZE)
static uint8_t *flash;
static long budget;      // ops left before the cut; < 0: none
static long ops;
static int bad_a;        // a flash gone bad: the programs of slot A write wrong bytes
static jmp_buf cut;

static const uint8_t *f_read(uint32_t ofs) { return flash + ofs; }
static void f_erase(uint32_t ofs, uint32_t len) {
  TEST_ASSERT_EQUAL_UINT32(0, ofs % FW_SECTOR);
  TEST_ASSERT_EQUAL_UINT32(0, len % FW_SECTOR);
  TEST_ASSERT_TRUE(ofs >= FW_BOOT_SIZE && ofs + len <= FLASH_END);
  ops++;
  if (budget == 0) { memset(flash + ofs, 0xFF, len / 2); longjmp(cut, 1); }
  if (budget > 0) budget--;
  memset(flash + ofs, 0xFF, len);
}
static void f_program(uint32_t ofs, const uint8_t *d, uint32_t len) {
  TEST_ASSERT_EQUAL_UINT32(0, ofs % FW_PAGE);
  TEST_ASSERT_EQUAL_UINT32(0, len % FW_PAGE);
  TEST_ASSERT_TRUE(ofs >= FW_BOOT_SIZE && ofs + len <= FLASH_END);
  ops++;
  uint32_t n = len;
  if (budget == 0) n = len / 2;
  for (uint32_t i = 0; i < n; i++) flash[ofs + i] &= d[i] ^ (bad_a && ofs >= FW_SLOT_A && ofs < FW_SLOT_B ? 0x10 : 0);
  if (budget == 0) longjmp(cut, 1);
  if (budget > 0) budget--;
}
static uint8_t sector_buf[FW_SECTOR];
static const fw_flash_ops_t fo = { f_read, f_erase, f_program, sector_buf };

static uint8_t *img_old, *img_new;      // whole images: the header page and the program
static uint32_t len_old, len_new;

static uint8_t *make_image(uint8_t hw, const char *ver, uint32_t size, int seed, uint32_t *len) {
  uint8_t *p = malloc(FW_HDR_SIZE + size);
  memset(p, 0xFF, FW_HDR_SIZE);
  for (uint32_t i = 0; i < size; i++) p[FW_HDR_SIZE + i] = (uint8_t) (i * 13 + seed + (i >> 9));
  fw_hdr_make((fw_hdr_t *) p, hw, ver, p + FW_HDR_SIZE, size);
  *len = FW_HDR_SIZE + size;
  return p;
}

// an image staged as the firmware does it; false: refused
static bool stage(const uint8_t *img, uint32_t len, uint8_t hw) {
  for (uint32_t k = 0; k * FW_SECTOR < len; k++) {
    uint32_t n = len - k * FW_SECTOR < FW_SECTOR ? len - k * FW_SECTOR : FW_SECTOR;
    if (!fw_stage_sector(&fo, k, img + k * FW_SECTOR, n)) return false;
  }
  return fw_stage_end(&fo, (const fw_hdr_t *) img, hw);
}

static void put_a(const uint8_t *img, uint32_t len) { memcpy(flash + FW_SLOT_A, img, len); }
static bool a_is(const uint8_t *img, uint32_t len) { return memcmp(flash + FW_SLOT_A, img, len) == 0; }
static bool b_waits(void) { return fw_hdr_ok((const fw_hdr_t *) (flash + FW_SLOT_B), 0); }

void setUp() {
  memset(flash, 0xFF, FLASH_END);
  budget = -1;
  ops = 0;
  bad_a = 0;
  put_a(img_old, len_old);
}
void tearDown() {}

// layout 2 in the 2 MB of a 25Q16: no offset past it (a 25Q16 ignores the high address bits:
// 0x410000 of layout 1 was slot A), the slots apart, the boot info in the bootloader's room
static void test_layout() {
  TEST_ASSERT_EQUAL_UINT32(0x200000, FW_FLASH_SIZE);
  TEST_ASSERT_TRUE(FW_SLOT_B + FW_SLOT_SIZE <= FW_FLASH_SIZE);
  TEST_ASSERT_TRUE(FW_SLOT_A + FW_SLOT_SIZE <= FW_SLOT_B);
  TEST_ASSERT_EQUAL_UINT32(FW_BOOT_SIZE, FW_SLOT_A);
  TEST_ASSERT_TRUE(FW_BOOT_INFO + FW_SECTOR <= FW_BOOT_SIZE);
  TEST_ASSERT_EQUAL_UINT32(0, FW_SLOT_B % FW_SECTOR);
  TEST_ASSERT_EQUAL_UINT32(0, FW_SLOT_SIZE % FW_SECTOR);
}

static void test_boot_info() {
  fw_boot_info_t b = { FW_BOOT_MAGIC, FW_LAYOUT, 0xFFFF };
  TEST_ASSERT_EQUAL_UINT32(8, sizeof(b));
  TEST_ASSERT_TRUE(fw_boot_info_ok(&b));
  b.layout = 1;                               // never written by layout 1: the old bootloader
  TEST_ASSERT_FALSE(fw_boot_info_ok(&b));
  memset(&b, 0xFF, sizeof(b));                // an erased flash (the uf2 of v26120501)
  TEST_ASSERT_FALSE(fw_boot_info_ok(&b));
  memset(&b, 0, sizeof(b));
  TEST_ASSERT_FALSE(fw_boot_info_ok(&b));
}

static void test_header() {
  const fw_hdr_t *h = (const fw_hdr_t *) img_new;
  TEST_ASSERT_EQUAL_UINT32(40, sizeof(fw_hdr_t));
  TEST_ASSERT_TRUE(fw_hdr_ok(h, 3));
  TEST_ASSERT_TRUE(fw_hdr_ok(h, 0));
  TEST_ASSERT_FALSE(fw_hdr_ok(h, 1));
  fw_hdr_t bad = *h;
  bad.size++;
  TEST_ASSERT_FALSE(fw_hdr_ok(&bad, 0));    // the header crc
  bad = *h;                                   // an image of layout 1 (v26120501), its crc right
  bad.layout = 1;
  bad.hdr_crc = kg_crc32_final(kg_crc32_update(KG_CRC32_INIT, (const uint8_t *) &bad, offsetof(fw_hdr_t, hdr_crc)));
  TEST_ASSERT_FALSE(fw_hdr_ok(&bad, 0));
  TEST_ASSERT_EQUAL(2, h->layout);
  TEST_ASSERT_EQUAL_STRING("26120501", h->version);
}

static void test_update() {
  TEST_ASSERT_TRUE(stage(img_new, len_new, 3));
  TEST_ASSERT_TRUE(b_waits());
  TEST_ASSERT_TRUE(a_is(img_old, len_old));
  TEST_ASSERT_TRUE(fw_boot(&fo));
  TEST_ASSERT_TRUE(a_is(img_new, len_new));
  TEST_ASSERT_FALSE(b_waits());
  ops = 0;
  TEST_ASSERT_TRUE(fw_boot(&fo));            // the next boot: the headers only
  TEST_ASSERT_EQUAL(0, ops);
}

static void test_other_board_refused() {
  TEST_ASSERT_FALSE(stage(img_new, len_new, 1));
  TEST_ASSERT_FALSE(b_waits());
  TEST_ASSERT_TRUE(fw_boot(&fo));
  TEST_ASSERT_TRUE(a_is(img_old, len_old));
}

static void test_bad_program_refused() {
  uint8_t *img = malloc(len_new);
  memcpy(img, img_new, len_new);
  img[len_new - 5] ^= 1;                      // a byte changed on the way
  TEST_ASSERT_FALSE(stage(img, len_new, 3));
  TEST_ASSERT_FALSE(b_waits());
  free(img);
}

// B with a good header, a program gone bad: dropped, A kept
static void test_b_rotten() {
  TEST_ASSERT_TRUE(stage(img_new, len_new, 3));
  flash[FW_SLOT_B + len_new - 1] ^= 0x80;
  TEST_ASSERT_TRUE(fw_boot(&fo));
  TEST_ASSERT_TRUE(a_is(img_old, len_old));
  TEST_ASSERT_FALSE(b_waits());
}

static void test_empty_flash() {
  memset(flash, 0xFF, FLASH_END);
  TEST_ASSERT_FALSE(fw_boot(&fo));
}

// a power cut at every erase / program of the staging: the old one runs; only a cut inside the
// program of B's header page (whose first half has all of the header) may leave the new one waiting
static void test_cut_while_staging() {
  setUp();
  TEST_ASSERT_TRUE(stage(img_new, len_new, 3));
  long total = ops;
  for (long n = 0; n < total; n++) {
    setUp();
    budget = n;
    if (!setjmp(cut)) { stage(img_new, len_new, 3); TEST_FAIL_MESSAGE("no cut"); }
    budget = -1;
    bool waits = b_waits();
    if (n < total - 1) TEST_ASSERT_FALSE(waits);
    TEST_ASSERT_TRUE(fw_boot(&fo));
    TEST_ASSERT_TRUE(waits ? a_is(img_new, len_new) : a_is(img_old, len_old));
  }
}

// a power cut at every erase / program of the copy, then again at the same point of the next
// boot's copy: in the end the new one runs
static void test_cut_while_copying() {
  TEST_ASSERT_TRUE(stage(img_new, len_new, 3));
  ops = 0;
  TEST_ASSERT_TRUE(fw_boot(&fo));
  long total = ops;
  for (long n = 0; n < total; n++) {
    for (int twice = 1; twice <= 2; twice++) {
      setUp();
      TEST_ASSERT_TRUE(stage(img_new, len_new, 3));
      for (int c = 0; c < twice; c++) {
        budget = n;
        if (!setjmp(cut)) fw_boot(&fo);
        budget = -1;
      }
      TEST_ASSERT_TRUE(fw_boot(&fo));
      TEST_ASSERT_TRUE(a_is(img_new, len_new));
      TEST_ASSERT_FALSE(b_waits());
    }
  }
}

// a shorter image after a longer one: the end of the old program stays behind the new one
static void test_shorter() {
  uint32_t len;
  uint8_t *img = make_image(3, "26120600", 3000, 9, &len);
  TEST_ASSERT_TRUE(stage(img, len, 3));
  TEST_ASSERT_TRUE(fw_boot(&fo));
  TEST_ASSERT_TRUE(a_is(img, len));
  free(img);
}

// slot A cannot be written: no start (the bootrom's drive), B still waits; the next start, the
// flash good again, copies it
static void test_copy_fails() {
  TEST_ASSERT_TRUE(stage(img_new, len_new, 3));
  bad_a = 1;
  TEST_ASSERT_FALSE(fw_boot(&fo));
  TEST_ASSERT_TRUE(b_waits());
  bad_a = 0;
  TEST_ASSERT_TRUE(fw_boot(&fo));
  TEST_ASSERT_TRUE(a_is(img_new, len_new));
  TEST_ASSERT_FALSE(b_waits());
}

int main() {
  flash = malloc(FLASH_END);
  img_old = make_image(3, "26120400", 20000 + 3, 1, &len_old);
  img_new = make_image(3, "26120501", 3 * FW_SECTOR + 517, 2, &len_new);
  UNITY_BEGIN();
  RUN_TEST(test_layout);
  RUN_TEST(test_boot_info);
  RUN_TEST(test_header);
  RUN_TEST(test_update);
  RUN_TEST(test_other_board_refused);
  RUN_TEST(test_bad_program_refused);
  RUN_TEST(test_b_rotten);
  RUN_TEST(test_empty_flash);
  RUN_TEST(test_cut_while_staging);
  RUN_TEST(test_cut_while_copying);
  RUN_TEST(test_shorter);
  RUN_TEST(test_copy_fails);
  return UNITY_END();
}
