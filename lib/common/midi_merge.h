#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "kg_ring.h"

#ifdef __cplusplus
extern "C" {
#endif

// Two MIDI byte streams into the one MIDI IN of a core (PORT 2): the USB MIDI keyboard (host side)
// and the PC (the USB MIDI interface of the device side). Each put is whole messages of one source;
// they are passed on as they come, except while the other source is in a SysEx (F0 .. F7, which may
// span many puts): then they wait in that source's buffer and follow the end of the SysEx. Real time
// bytes (F8..FF) always pass at once (MIDI allows them inside a SysEx). A SysEx with no byte for
// MIDI_MERGE_TIMEOUT_MS ends (the core sees the next status byte as its end, as MIDI says).
#define MIDI_MERGE_SOURCES 2
#define MIDI_MERGE_NONE 0xFF
#define MIDI_MERGE_TIMEOUT_MS 500u

typedef void (*midi_merge_emit_fn)(void *ctx, uint8_t byte);

typedef struct {
  uint8_t owner;            // the source in a SysEx, or MIDI_MERGE_NONE
  uint32_t last_ms;         // the time of the owner's last byte
  kg_ring_t wait[MIDI_MERGE_SOURCES];
  uint32_t dropped;         // bytes lost: a waiting buffer was full
  midi_merge_emit_fn emit;
  void *ctx;
} midi_merge_t;

// bufs: one buffer of size bytes per source (the bytes that wait)
void midi_merge_init(midi_merge_t *m, uint8_t *const bufs[MIDI_MERGE_SOURCES], uint32_t size,
                     midi_merge_emit_fn emit, void *ctx);
void midi_merge_put(midi_merge_t *m, uint8_t src, const uint8_t *bytes, uint32_t n, uint32_t now_ms);
// ends a SysEx that timed out and passes on what waited (call it now and then)
void midi_merge_tick(midi_merge_t *m, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
