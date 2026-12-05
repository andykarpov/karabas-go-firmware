#include "esp_serial.h"
#include <stdlib.h>
#include <string.h>
#include "kg_ring.h"

#define ESP_SERIAL_RING 4096

// the rings only while the console is open (8 KB nothing else needs)
static uint8_t *bufs = NULL;
static kg_ring_t rx, tx;
static esp_serial_send_t send_byte = NULL;

void esp_serial_begin(esp_serial_send_t send) {
  send_byte = send;
}

bool esp_serial_open(void) {
  if (!bufs) {
    bufs = malloc(2 * ESP_SERIAL_RING);
    if (!bufs) return false;
  }
  rx = (kg_ring_t) { bufs, ESP_SERIAL_RING, 0, 0 };
  tx = (kg_ring_t) { bufs + ESP_SERIAL_RING, ESP_SERIAL_RING, 0, 0 };
  return true;
}

void esp_serial_close(void) {
  free(bufs);
  bufs = NULL;
}

static bool on(void) { return send_byte && bufs; }

void esp_serial_rx_push(uint8_t c) {
  if (on()) kg_ring_put(&rx, c);
}

bool esp_serial_handle(void) {
  if (!on()) return false;
  int c = kg_ring_get(&tx);
  if (c < 0) return false;
  send_byte((uint8_t) c);
  return true;
}

int esp_serial_read(void) {
  return on() ? kg_ring_get(&rx) : -1;
}

int esp_serial_available(void) {
  return on() ? (int) kg_ring_count(&rx) : 0;
}

int esp_serial_available_for_write(void) {
  return on() ? (int) kg_ring_free(&tx) : 0;
}

size_t esp_serial_write(const uint8_t *buf, size_t len) {
  if (!on()) return 0;
  for (size_t i = 0; i < len; i++) kg_ring_put(&tx, buf[i]);
  return len;
}
