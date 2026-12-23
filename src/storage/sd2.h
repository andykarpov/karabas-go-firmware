#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The second SD card: the slot of the FPGA. The boot core passes it through to the MCU link
// (kg_mcu ENABLE_SD2: SCK / MOSI / MISO of SPI0, chip select PIN_MCU_SD2_CS), so it is reached
// only while the boot core runs. Every call holds the SPI bus lock.

bool sd2_begin();                 // sets the card up (again)
uint32_t sd2_sector_count();
bool sd2_cid(uint8_t cid[16]);    // the card's CID: false if it does not answer
bool sd2_answers();               // a card is in the slot (one CMD0, under 1 ms; then sd2_begin)
// one try, no setup again (a core request must not wait INIT_MS for a card that is gone)
bool sd2_read_once(uint32_t sector, uint8_t *dst, uint32_t count);
bool sd2_write_once(uint32_t sector, const uint8_t *src, uint32_t count);
bool sd2_read(uint32_t sector, uint8_t *dst, uint32_t count); // a failure: set up again, one more try
bool sd2_write(uint32_t sector, const uint8_t *src, uint32_t count);
void sd2_sync();
// since the start: blocks read, those with a wrong CRC16 (read again), given up, taken as they
// are (two readings the same, the card's CRC16 not true): AT+KARABAS=state
void sd2_crc_stats(uint32_t *blocks, uint32_t *errors, uint32_t *lost, uint32_t *odd);

// AT+KARABAS=sd2test: card info, then reads at a few SPI clocks, with a link frame between the
// blocks, so the clock changes as it does in use. Nothing is written. The report goes out
// through out (the serial bridge).
typedef void (*sd2_out_t)(const char *text);
void sd2_test(sd2_out_t out);

#ifdef __cplusplus
}
#endif
