// The USB MIDI interface of the device side and the merge of the two MIDI sources into PORT 2
// (midi_device.h). TinyUSB's MIDI device class runs in the USBD task (core 0), the keyboard in the USB
// task (core 1): the merger is under a FreeRTOS mutex. The bytes go to the core one LINK_EV_MIDI event
// each (the INPUT task sends them, PORT 2 PUT): the PC is read only while that queue has room, so a
// bank dump of the PC waits in TinyUSB (the endpoint NAKs) instead of being lost.

#include "midi_device.h"
#include "tusb.h"
#include "midi_merge.h"
#include "fpga/link.h"
#include "fpga/link_api.h"
#include "pico/time.h"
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

// the PC: as much as the event queue takes now
static void pc_read(void) {
  uint8_t buf[48];
  if (!rd_lock || xSemaphoreTake(rd_lock, 0) != pdTRUE) return;   // the other task reads now
  while (tud_midi_available() && link_event_room() > QUEUE_MARGIN + sizeof(buf)) {
    const uint32_t n = tud_midi_stream_read(buf, sizeof(buf));
    if (n == 0) break;
    pc_rx += n;
    if (link_has(LINK_CAP_MIDI)) midi_device_in(MIDI_SRC_PC, buf, n);
  }
  xSemaphoreGive(rd_lock);
}

void tud_midi_rx_cb(uint8_t itf) {
  (void) itf;
  pc_read();
}

void midi_device_tick(void) {
  if (!lock) return;
  if (tud_midi_mounted()) pc_read();
  xSemaphoreTake(lock, portMAX_DELAY);
  midi_merge_tick(&merge, to_ms_since_boot(get_absolute_time()));
  xSemaphoreGive(lock);
}

void midi_device_from_core(const uint8_t *bytes, uint32_t n) {
  core_rx += n;
  if (!tud_midi_mounted()) return;
  const uint32_t w = tud_midi_stream_write(0, bytes, n);
  pc_tx += w;
  dropped += n - w;
}

void midi_device_stats(midi_device_stats_t *s) {
  s->pc_rx = pc_rx; s->pc_tx = pc_tx; s->core_rx = core_rx;
  s->dropped = dropped + merge.dropped;
  s->mounted = tud_midi_mounted();
}
