#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The MIDI IN of the core (PORT 2) from two sources: the USB MIDI keyboard (midi_host, core 1) and the
// PC through the USB MIDI interface of the device (cable 0, "Karabas MIDI"), merged by lib/common
// midi_merge (a SysEx of one source is never cut by the other). The other way, the bytes the core
// writes to PORT 2 go to the PC (SysEx dumps for an editor there). Only cores with LINK_CAP_MIDI.
enum { MIDI_SRC_KEYBOARD = 0, MIDI_SRC_PC = 1 };

void midi_device_init(void);
// whole messages of one source to the core
void midi_device_in(uint8_t src, const uint8_t *bytes, uint32_t n);
// APP: the PC bytes that waited for room, the end of a SysEx that timed out
void midi_device_tick(void);
// link: the bytes of the core's PORT 2 to the PC (dropped when no PC is there)
void midi_device_from_core(const uint8_t *bytes, uint32_t n);
// link: how many bytes of PORT 2 to read now (0 while the last ones wait for the PC: the core's fifo
// fills and its writer waits, a back pressure instead of a loss)
uint32_t midi_device_core_room(void);

typedef struct {
  uint32_t pc_rx, pc_tx, core_rx, dropped;
  bool mounted;
} midi_device_stats_t;
void midi_device_stats(midi_device_stats_t *stats);

#ifdef __cplusplus
}
#endif
