#pragma once

#include "tusb.h"
#include "host/usbh_pvt.h"

#ifdef __cplusplus
extern "C" {
#endif

// USB MIDI keyboards (docs/usb_midi_plan.md): the IN endpoint of one MIDI Streaming
// interface, its bytes as LINK_EV_MIDI events to cores with LINK_CAP_MIDI (PORT 2). USB task (core 1) only.
extern usbh_class_driver_t const usbh_midi_driver;

typedef struct {
  uint32_t rx;      // MIDI bytes taken from the device
  uint32_t sent;    // bytes queued to the core
  uint32_t skipped; // bytes not queued: the core has no LINK_CAP_MIDI
  bool mounted;
} midi_host_stats_t;
void midi_host_stats(midi_host_stats_t *stats);

#ifdef __cplusplus
}
#endif
