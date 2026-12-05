// The USB MIDI interface of the device side and the merge of the two MIDI sources into PORT 2
// (midi_device.h). TinyUSB's MIDI device class runs in the USBD task (core 0), the keyboard in the USB
// task (core 1): the merger is under a FreeRTOS mutex. The bytes go to the core one LINK_EV_MIDI event
// each (the INPUT task sends them, PORT 2 PUT): the PC is read only while that queue has room, so a
// bank dump of the PC waits in TinyUSB (the endpoint NAKs) instead of being lost.

#include "midi_device.h"
#include "tusb.h"
#include "midi_merge.h"
#include "usb_midi.h"
#include "fpga/link.h"
#include "fpga/link_api.h"
#include "pico/time.h"
#include <string.h>
#include <FreeRTOS.h>
#include <semphr.h>

#define WAIT_SIZE 256          // the bytes of a source that wait for the end of the other's SysEx
#define QUEUE_MARGIN 128       // the events kept free for the keys and the mouse

static midi_merge_t merge;
static uint8_t wait_kbd[WAIT_SIZE], wait_pc[WAIT_SIZE];
static StaticSemaphore_t lock_buf, rd_lock_buf;
static SemaphoreHandle_t lock, rd_lock;   // the merger; the reads of the PC (USBD and APP both read)
static uint8_t seq;
static volatile uint32_t pc_rx, pc_tx, core_rx, dropped;

static void emit(void *ctx, uint8_t b) {
  (void) ctx;
  if (link_has(LINK_CAP_MIDI)) link_hid_queue(LINK_EV_MIDI, seq++, b);
}

void midi_device_init(void) {
  uint8_t *const bufs[MIDI_MERGE_SOURCES] = { wait_kbd, wait_pc };
  midi_merge_init(&merge, bufs, WAIT_SIZE, emit, NULL);
  lock = xSemaphoreCreateMutexStatic(&lock_buf);
  rd_lock = xSemaphoreCreateMutexStatic(&rd_lock_buf);
}

void midi_device_in(uint8_t src, const uint8_t *bytes, uint32_t n) {
  if (!lock) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  midi_merge_put(&merge, src, bytes, n, to_ms_since_boot(get_absolute_time()));
  xSemaphoreGive(lock);
}

// the PC: as much as the event queue takes now, a USB-MIDI packet per put (a whole message, or a part
// of a SysEx: the merger keeps those whole)
static void pc_read(void) {
  if (!rd_lock || xSemaphoreTake(rd_lock, 0) != pdTRUE) return;   // the other task reads now
  uint8_t pkt[4], out[3];
  while (link_event_room() > QUEUE_MARGIN && tud_midi_packet_read(pkt)) {
    const uint8_t n = kg_usb_midi_packet_all(pkt, out);
    pc_rx += n;
    if (n && link_has(LINK_CAP_MIDI)) midi_device_in(MIDI_SRC_PC, out, n);
  }
  xSemaphoreGive(rd_lock);
}

void tud_midi_rx_cb(uint8_t itf) {
  (void) itf;
  pc_read();
}

// the bytes of the core that the tx fifo did not take yet (APP only: the link and this tick)
#define CORE_STUCK_MS 1000u   // a PC that reads nothing: the rest is dropped
static uint8_t pend[255];
static uint32_t pend_n, pend_ms;

static void pend_flush(void) {
  if (!pend_n) return;
  if (!tud_midi_mounted() || to_ms_since_boot(get_absolute_time()) - pend_ms > CORE_STUCK_MS) {
    dropped += pend_n;
    pend_n = 0;
    return;
  }
  const uint32_t w = tud_midi_stream_write(0, pend, pend_n);
  if (w) {
    pc_tx += w;
    pend_n -= w;
    memmove(pend, pend + w, pend_n);
    pend_ms = to_ms_since_boot(get_absolute_time());
  }
}

uint32_t midi_device_core_room(void) {
  pend_flush();
  return pend_n ? 0 : sizeof(pend);
}

void midi_device_tick(void) {
  if (!lock) return;
  pend_flush();
  if (tud_midi_mounted()) pc_read();
  xSemaphoreTake(lock, portMAX_DELAY);
  midi_merge_tick(&merge, to_ms_since_boot(get_absolute_time()));
  xSemaphoreGive(lock);
}

void midi_device_from_core(const uint8_t *bytes, uint32_t n) {
  core_rx += n;
  if (!tud_midi_mounted()) { dropped += n; return; }
  if (n > sizeof(pend) - pend_n) { dropped += n - (sizeof(pend) - pend_n); n = sizeof(pend) - pend_n; }
  memcpy(pend + pend_n, bytes, n);
  if (!pend_n) pend_ms = to_ms_since_boot(get_absolute_time());
  pend_n += n;
  pend_flush();
}

void midi_device_stats(midi_device_stats_t *s) {
  s->pc_rx = pc_rx; s->pc_tx = pc_tx; s->core_rx = core_rx;
  s->dropped = dropped + merge.dropped;
  s->mounted = tud_midi_mounted();
}
