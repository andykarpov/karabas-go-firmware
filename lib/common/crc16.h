#pragma once

// CRC-16 of SD card data blocks (CRC-16/XMODEM: polynomial 1021, start 0, high bit first). The
// card sends it high byte first after every block. Pure C.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Feed len bytes into a running crc (start with 0).
uint16_t kg_crc16_update(uint16_t crc, const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
