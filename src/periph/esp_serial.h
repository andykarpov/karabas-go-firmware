#pragma once

// The uart of the ESP8266 behind the fpga (Mini G), bridged by the BOOT core (PORT 1 of link v2):
// the console of AT+KARABAS=esp. The received bytes and the bytes to send wait in rings of 4 KB,
// taken from the heap while the console is open (bytes meanwhile are dropped); a full ring drops
// bytes. APP only: the link handler pushes, the main loop sends.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*esp_serial_send_t)(uint8_t c); // one byte to the fpga

void esp_serial_begin(esp_serial_send_t send);
bool esp_serial_open(void);                   // the rings, empty; false: no memory
void esp_serial_close(void);
void esp_serial_rx_push(uint8_t c);           // a byte from the ESP
bool esp_serial_handle(void);                 // sends one queued byte; false if there was none

int esp_serial_read(void);                    // -1 if nothing came
int esp_serial_available(void);

int esp_serial_available_for_write(void);
size_t esp_serial_write(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
