#include <unity.h>
#include <string.h>
#include "midi_merge.h"

static uint8_t out[512];
static uint32_t nout;
static uint8_t buf0[16], buf1[16];
static midi_merge_t m;

static void emit(void *ctx, uint8_t b) { (void) ctx; out[nout++] = b; }

void setUp() {
  uint8_t *const bufs[2] = { buf0, buf1 };
  nout = 0;
  midi_merge_init(&m, bufs, sizeof(buf0), emit, NULL);
}
void tearDown() {}

#define PUT(src, t, ...) do { const uint8_t b_[] = { __VA_ARGS__ }; midi_merge_put(&m, src, b_, sizeof(b_), t); } while (0)
#define EXPECT(...) do { const uint8_t e_[] = { __VA_ARGS__ }; TEST_ASSERT_EQUAL_UINT32(sizeof(e_), nout); \
                         TEST_ASSERT_EQUAL_HEX8_ARRAY(e_, out, sizeof(e_)); } while (0)

static void test_plain_messages_pass() {
  PUT(0, 0, 0x90, 0x3C, 0x64);
  PUT(1, 1, 0xB0, 0x07, 0x40);
  PUT(0, 2, 0x80, 0x3C, 0x00);
  EXPECT(0x90, 0x3C, 0x64, 0xB0, 0x07, 0x40, 0x80, 0x3C, 0x00);
}

static void test_notes_wait_behind_a_sysex() {
  PUT(1, 0, 0xF0, 0x43, 0x00);           // the PC starts a bank dump
  PUT(0, 1, 0x90, 0x3C, 0x64);           // a key: waits
  PUT(1, 2, 0x09, 0x20, 0x11);
  EXPECT(0xF0, 0x43, 0x00, 0x09, 0x20, 0x11);
  PUT(1, 3, 0x22, 0xF7);                 // the end: the note follows
  EXPECT(0xF0, 0x43, 0x00, 0x09, 0x20, 0x11, 0x22, 0xF7, 0x90, 0x3C, 0x64);
}

static void test_realtime_passes_inside_a_sysex() {
  PUT(1, 0, 0xF0, 0x43);
  PUT(0, 1, 0xF8);
  PUT(1, 2, 0x01, 0xF7);
  EXPECT(0xF0, 0x43, 0xF8, 0x01, 0xF7);
}

static void test_timeout_ends_a_stuck_sysex() {
  PUT(1, 0, 0xF0, 0x43, 0x00);
  PUT(0, 100, 0x90, 0x3C, 0x64);
  EXPECT(0xF0, 0x43, 0x00);
  midi_merge_tick(&m, MIDI_MERGE_TIMEOUT_MS);   // not yet: counted from the PC's last byte (at 0)
  EXPECT(0xF0, 0x43, 0x00);
  midi_merge_tick(&m, MIDI_MERGE_TIMEOUT_MS + 1);
  EXPECT(0xF0, 0x43, 0x00, 0x90, 0x3C, 0x64);
}

static void test_waiting_sysex_follows_whole() {
  PUT(1, 0, 0xF0, 0x01);
  PUT(0, 1, 0xF0, 0x02, 0x03);           // the keyboard's own SysEx waits
  PUT(1, 2, 0x90, 0x3C, 0x64);           // a status byte from the PC ends its SysEx (no F7)
  PUT(1, 3, 0x80, 0x3C, 0x00);           // now the keyboard holds the line: this waits
  EXPECT(0xF0, 0x01, 0x90, 0x3C, 0x64, 0xF0, 0x02, 0x03);
  PUT(0, 4, 0xF7);
  EXPECT(0xF0, 0x01, 0x90, 0x3C, 0x64, 0xF0, 0x02, 0x03, 0xF7, 0x80, 0x3C, 0x00);
}

static void test_full_buffer_drops() {
  PUT(1, 0, 0xF0);
  for (int i = 0; i < 20; i++) PUT(0, 1, 0xC0, (uint8_t) i);
  TEST_ASSERT_EQUAL_UINT32(40 - 16, m.dropped);   // a ring of 16 holds 16
}

// the PC side puts one USB-MIDI packet at a time: a SysEx in packets of 3 must not let a note in
static void test_sysex_in_packets() {
  PUT(1, 0, 0xF0, 0x43, 0x00);
  PUT(0, 1, 0x90, 0x3C, 0x64);
  PUT(1, 2, 0x09, 0x20, 0x00);
  PUT(0, 3, 0x80, 0x3C, 0x00);
  PUT(1, 4, 0x55, 0xF7);
  EXPECT(0xF0, 0x43, 0x00, 0x09, 0x20, 0x00, 0x55, 0xF7, 0x90, 0x3C, 0x64, 0x80, 0x3C, 0x00);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_plain_messages_pass);
  RUN_TEST(test_notes_wait_behind_a_sysex);
  RUN_TEST(test_realtime_passes_inside_a_sysex);
  RUN_TEST(test_timeout_ends_a_stuck_sysex);
  RUN_TEST(test_waiting_sysex_follows_whole);
  RUN_TEST(test_full_buffer_drops);
  RUN_TEST(test_sysex_in_packets);
  return UNITY_END();
}
