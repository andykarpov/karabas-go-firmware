// lib/sd/sd_card.c against a card made up here (SPI mode, SDHC), whose line spoils bits on order
#include <unity.h>
#include <string.h>
#include "crc16.h"
#include "../../lib/sd/sd_card.c"

#define SECTORS 64
static uint8_t disk[SECTORS][512];
static uint8_t cid[16];

// the card: what it sends next, a block after another while a multiple read goes on
static uint8_t out[600], in[6];
static int nout, aout, nin;
static bool selected, app, multi;
static uint32_t next;
// the line: block number n (counted over the test) has bit spoil[n] flipped; -1: none
#define BLOCKS 64
static int spoil[BLOCKS];
static int blocks_sent;
static bool no_true_crc;
static int acquired, cmd17, cmd18, cmd12;

static void put1(uint8_t b) { out[nout++] = b; }
static void put_block(const uint8_t *b, int n) {
  put1(0xFF);
  put1(0xFE);
  int at = nout;
  memcpy(out + nout, b, (size_t) n);
  nout += n;
  uint16_t c = no_true_crc ? 0xFFFF : kg_crc16_update(0, b, (size_t) n);
  put1((uint8_t) (c >> 8));
  put1((uint8_t) c);
  TEST_ASSERT_TRUE(blocks_sent < BLOCKS);
  int s = spoil[blocks_sent++];
  if (s >= 0) out[at + s / 8] ^= (uint8_t) (1 << (s % 8)); // from n * 8 on: in the CRC16 itself
}
static void command_in(void) {
  uint32_t arg = (uint32_t) in[1] << 24 | (uint32_t) in[2] << 16 | (uint32_t) in[3] << 8 | in[4];
  uint8_t c = in[0] & 0x3F;
  nout = aout = 0;
  put1(0xFF);
  put1(0xFF);
  bool was_app = app;
  app = false;
  switch (c) {
  case 0: put1(1); break;
  case 8: put1(1); put1(0); put1(0); put1(1); put1(0xAA); break;
  case 55: put1(1); app = true; break;
  case 41: put1(was_app ? 0 : 4); break;
  case 58: put1(0); put1(0xC0); put1(0xFF); put1(0x80); put1(0); break;
  case 10: put1(0); put_block(cid, 16); break;
  case 17: cmd17++; put1(0); put_block(disk[arg], 512); break;
  case 18: cmd18++; put1(0); multi = true; next = arg; break;
  case 12: cmd12++; multi = false; put1(0); break;
  default: put1(4);
  }
}
static uint8_t byte(uint8_t tx) {
  if (!selected) return 0xFF;
  if (nin || (tx & 0xC0) == 0x40) {
    in[nin++] = tx;
    if (nin == 6) { nin = 0; command_in(); }
    return 0xFF;
  }
  if (aout == nout && multi) { nout = aout = 0; put_block(disk[next++ % SECTORS], 512); }
  return aout < nout ? out[aout++] : 0xFF;
}
static void b_acquire(void *x) { (void) x; TEST_ASSERT_EQUAL(0, acquired); acquired++; }
static void b_release(void *x) { (void) x; TEST_ASSERT_EQUAL(1, acquired); acquired--; }
static void b_cs(void *x, bool s) { (void) x; selected = s; if (!s) { nin = nout = aout = 0; } }
static void b_clock(void *x, uint32_t hz) { (void) x; (void) hz; }
static void b_send(void *x, const uint8_t *b, size_t n) { (void) x; while (n--) byte(*b++); }
static void b_recv(void *x, uint8_t *b, size_t n) { (void) x; while (n--) *b++ = byte(0xFF); }

static sd_spi_bus_t bus = { b_acquire, b_release, b_cs, b_clock, b_send, b_recv, NULL, false, true };
static sd_card_t card;
static uint8_t got[SECTORS * 512];

void setUp() {
  for (int s = 0; s < SECTORS; s++) for (int i = 0; i < 512; i++) disk[s][i] = (uint8_t) (s * 31 + i * 7 + (i >> 8));
  for (int i = 0; i < 16; i++) cid[i] = (uint8_t) (0x9F - i);
  for (int i = 0; i < BLOCKS; i++) spoil[i] = -1;
  blocks_sent = cmd17 = cmd18 = cmd12 = acquired = nin = nout = aout = 0;
  selected = app = multi = no_true_crc = false;
  bus.dedicated = false;
  bus.check_crc = true;
  memset(&card, 0, sizeof(card));
  memset(got, 0xEE, sizeof(got));
  TEST_ASSERT_TRUE(sd_card_begin(&card, &bus, 12000000));
  TEST_ASSERT_EQUAL(SD_CARD_SDHC, card.type);
}
void tearDown() {}

static void counters(uint32_t blocks, uint32_t errors, uint32_t lost, uint32_t odd) {
  TEST_ASSERT_EQUAL_UINT32(blocks, card.blocks);
  TEST_ASSERT_EQUAL_UINT32(errors, card.crc_errors);
  TEST_ASSERT_EQUAL_UINT32(lost, card.crc_lost);
  TEST_ASSERT_EQUAL_UINT32(odd, card.crc_odd);
  if (!bus.dedicated) TEST_ASSERT_EQUAL(0, acquired);
}

static void test_clean() {
  TEST_ASSERT_TRUE(sd_card_read(&card, 5, got, 1));
  TEST_ASSERT_EQUAL_MEMORY(disk[5], got, 512);
  TEST_ASSERT_TRUE(sd_card_read(&card, 8, got, 8));
  TEST_ASSERT_EQUAL_MEMORY(disk[8], got, 8 * 512);
  counters(9, 0, 0, 0);
  TEST_ASSERT_EQUAL(1, cmd17);
  TEST_ASSERT_EQUAL(1, cmd18);
}

static void test_one_bit_is_read_again() {
  for (int bit = 0; bit < 514 * 8; bit += 37) { // the data, and the CRC16 itself
    setUp();
    spoil[0] = bit;
    TEST_ASSERT_TRUE(sd_card_read(&card, 7, got, 1));
    TEST_ASSERT_EQUAL_MEMORY(disk[7], got, 512);
    // a spoilt CRC16 over right data: the second reading has both right
    counters(2, 1, 0, 0);
  }
}

static void test_in_the_middle_of_several() {
  spoil[2] = 100;  // the 3rd sector; from it on again
  spoil[3] = 2000; // and again, another bit
  spoil[7] = 9;    // a later one
  TEST_ASSERT_TRUE(sd_card_read(&card, 20, got, 8));
  TEST_ASSERT_EQUAL_MEMORY(disk[20], got, 8 * 512);
  TEST_ASSERT_EQUAL_HEX8(0xEE, got[8 * 512]);
  counters(8 + 3, 3, 0, 0);
  TEST_ASSERT_EQUAL(4, cmd18);
  TEST_ASSERT_EQUAL(4, cmd12); // every transfer ended
}

static void test_a_fault_that_repeats_is_taken() {
  // spoilt twice in the same bit: it cannot be told from a card without a true CRC16
  spoil[0] = spoil[1] = 77;
  TEST_ASSERT_TRUE(sd_card_read(&card, 30, got, 2));
  counters(3, 2, 0, 1);
  TEST_ASSERT_EQUAL_MEMORY(disk[31], got + 512, 512);
}

static void test_given_up() {
  for (int i = 0; i < SD_CRC_TRIES; i++) spoil[i] = 50 + i;
  TEST_ASSERT_FALSE(sd_card_read(&card, 3, got, 1));
  TEST_ASSERT_EQUAL(SD_ERR_READ_CRC, sd_card_error(&card));
  counters(SD_CRC_TRIES, SD_CRC_TRIES, 1, 0);
  TEST_ASSERT_TRUE(sd_card_read(&card, 3, got, 1)); // and the card goes on
  TEST_ASSERT_EQUAL_MEMORY(disk[3], got, 512);
}

static void test_card_without_true_crc() {
  no_true_crc = true;
  TEST_ASSERT_TRUE(sd_card_read(&card, 1, got, 1));
  TEST_ASSERT_EQUAL_MEMORY(disk[1], got, 512);
  TEST_ASSERT_TRUE(sd_card_read(&card, 40, got, 4));
  TEST_ASSERT_EQUAL_MEMORY(disk[40], got, 4 * 512);
  counters(10, 10, 0, 5);
}

static void test_not_checked() {
  bus.check_crc = false;
  spoil[0] = 5 * 8;
  TEST_ASSERT_TRUE(sd_card_read(&card, 1, got, 1));
  TEST_ASSERT_EQUAL_HEX8(disk[1][5] ^ 1, got[5]);
  counters(0, 0, 0, 0);
}

static void test_register() {
  uint8_t r[16];
  spoil[0] = 3;
  TEST_ASSERT_TRUE(sd_card_cid(&card, r));
  TEST_ASSERT_EQUAL_MEMORY(cid, r, 16);
  counters(2, 1, 0, 0);
}

static void test_open_transfer() {
  bus.dedicated = true;
  spoil[3] = 300;
  TEST_ASSERT_TRUE(sd_card_read(&card, 10, got, 2));
  TEST_ASSERT_TRUE(sd_card_read(&card, 12, got + 1024, 4));
  TEST_ASSERT_TRUE(sd_card_read(&card, 16, got + 6 * 512, 1));
  TEST_ASSERT_EQUAL_MEMORY(disk[10], got, 7 * 512);
  counters(8, 1, 0, 0);
  TEST_ASSERT_EQUAL(2, cmd18); // it goes on over the calls; once begun again
  TEST_ASSERT_TRUE(sd_card_sync(&card));
}

static void test_counters_live_over_a_new_begin() {
  spoil[0] = 1;
  TEST_ASSERT_TRUE(sd_card_read(&card, 0, got, 1));
  TEST_ASSERT_TRUE(sd_card_begin(&card, &bus, 12000000));
  counters(2, 1, 0, 0);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_clean);
  RUN_TEST(test_one_bit_is_read_again);
  RUN_TEST(test_in_the_middle_of_several);
  RUN_TEST(test_a_fault_that_repeats_is_taken);
  RUN_TEST(test_given_up);
  RUN_TEST(test_card_without_true_crc);
  RUN_TEST(test_not_checked);
  RUN_TEST(test_register);
  RUN_TEST(test_open_transfer);
  RUN_TEST(test_counters_live_over_a_new_begin);
  return UNITY_END();
}
