#include "midi_merge.h"

void midi_merge_init(midi_merge_t *m, uint8_t *const bufs[MIDI_MERGE_SOURCES], uint32_t size,
                     midi_merge_emit_fn emit, void *ctx) {
  m->owner = MIDI_MERGE_NONE;
  m->last_ms = 0;
  for (int i = 0; i < MIDI_MERGE_SOURCES; i++) kg_ring_init(&m->wait[i], bufs[i], size);
  m->dropped = 0;
  m->emit = emit;
  m->ctx = ctx;
}

static void flush(midi_merge_t *m, uint32_t now_ms);

// a byte of src, when src may send: passes it on and follows the SysEx state
static void pass(midi_merge_t *m, uint8_t src, uint8_t b, uint32_t now_ms) {
  m->emit(m->ctx, b);
  if (b >= 0xF8) return;
  if (b == 0xF0) {
    m->owner = src;
    m->last_ms = now_ms;
  } else if (m->owner == src) {
    m->last_ms = now_ms;
    if (b >= 0x80) m->owner = MIDI_MERGE_NONE; // F7 or any other status ends the SysEx
  }
}

// a put is whole messages: once its first byte waits, the rest waits too; what waited for the end of
// a SysEx follows the whole put (a message of src is never cut by the other source)
static void put_bytes(midi_merge_t *m, uint8_t src, const uint8_t *bytes, uint32_t n, uint32_t now_ms) {
  bool waits = false;
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t b = bytes[i];
    if (b >= 0xF8) {
      m->emit(m->ctx, b);
    } else if (!waits && (m->owner == MIDI_MERGE_NONE || m->owner == src) && kg_ring_count(&m->wait[src]) == 0) {
      pass(m, src, b, now_ms);
    } else {
      waits = true;
      if (!kg_ring_put(&m->wait[src], b)) m->dropped++;
    }
  }
  flush(m, now_ms);
}

// the bytes that waited, source by source, as long as no SysEx holds the line
static void flush(midi_merge_t *m, uint32_t now_ms) {
  for (int progress = 1; progress && m->owner == MIDI_MERGE_NONE;) {
    progress = 0;
    for (uint8_t s = 0; s < MIDI_MERGE_SOURCES && m->owner == MIDI_MERGE_NONE; s++) {
      while ((m->owner == MIDI_MERGE_NONE || m->owner == s) && kg_ring_count(&m->wait[s])) {
        pass(m, s, (uint8_t) kg_ring_get(&m->wait[s]), now_ms);
        progress = 1;
      }
    }
  }
}

void midi_merge_put(midi_merge_t *m, uint8_t src, const uint8_t *bytes, uint32_t n, uint32_t now_ms) {
  if (src >= MIDI_MERGE_SOURCES) return;
  midi_merge_tick(m, now_ms);
  put_bytes(m, src, bytes, n, now_ms);
}

void midi_merge_tick(midi_merge_t *m, uint32_t now_ms) {
  if (m->owner != MIDI_MERGE_NONE && now_ms - m->last_ms > MIDI_MERGE_TIMEOUT_MS) m->owner = MIDI_MERGE_NONE;
  // the owner's own bytes that waited behind the other's (a SysEx of its own taking over) come first
  if (m->owner != MIDI_MERGE_NONE) {
    const uint8_t s = m->owner;
    while (m->owner == s && kg_ring_count(&m->wait[s])) pass(m, s, (uint8_t) kg_ring_get(&m->wait[s]), now_ms);
  }
  flush(m, now_ms);
}
