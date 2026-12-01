#pragma once

// UART0 of the ESP32 on Go rev C (board_esp32_uart()) <-> USB CDC 2 ("Karabas ESP32 serial", -if04):
// its boot log and console, 8N1 at the speed of the CDC's line coding (115200 until a terminal sets
// one). PIO-UART on pio0 (two state machines), the received bytes in a DMA ring; APP moves the
// bytes (esp32_uart_tick()). Nothing on the other boards.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void esp32_uart_begin(void);
void esp32_uart_tick(void);
// the line coding of CDC 2 (USBD task): applied by the next tick
void esp32_uart_set_baud(uint32_t baud);

#ifdef __cplusplus
}
#endif
