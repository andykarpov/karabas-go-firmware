#pragma once

// The two sums of an SD card. CRC-16 of data blocks (CRC-16/XMODEM: polynomial 1021, start 0,
// high bit first), sent high byte first after every block; CRC-7 of commands. Pure C.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Feed len bytes into a running crc (start with 0).
uint16_t kg_crc16_update(uint16_t crc, const uint8_t *buf, size_t len);

// The last byte of an SD command: the CRC-7 of its first bytes and the end bit.
uint8_t kg_sd_crc7(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
