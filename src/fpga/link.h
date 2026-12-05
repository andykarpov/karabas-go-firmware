#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

void link_queue_init();
void link_os_init();                      // create the bus lock (before the tasks start)
void link_begin();
void link_set_freq(uint8_t mhz);          // core spi frequency, 0 or 255 = default 16 MHz

// SPI0 bus lock (recursive). Hold it around multi-frame sequences
// that must not interleave with other tasks (core config, rom / file transfers).
void spi_bus_lock();
void spi_bus_unlock();
void link_set_event_task(void *task);     // task woken by link_event_push (INPUT)
void link_poll();                         // once per main loop: the events of the core (INT up)

// the HID event queue of link_api (link_hid_queue / link_hid_queue_pop): from any core / irq,
// forwarded by the INPUT task
void link_event_push(uint8_t kind, uint8_t idx, uint8_t val);
bool link_queue_pop(queue_spi_t *packet);
uint32_t link_event_room(void);   // the free places of the event queue (link_event_push)
void link_report_drops();

// link v2 (docs/link_v2.md)
bool link2_int(void);  // INT of the core is up
// one packet: txlen bytes of tx (the turnaround byte included), then rxlen bytes read into rx
void link2_xfer(const uint8_t *tx, size_t txlen, uint8_t *rx, size_t rxlen);
// the same with the bytes sent in two parts (a header, then data straight from their buffer)
void link2_xfer2(const uint8_t *tx, size_t txlen, const uint8_t *tx2, size_t tx2len, uint8_t *rx, size_t rxlen);
void link_v2_service(void); // link_api.c: the events of the core while INT is up

#ifdef __cplusplus
}
#endif
