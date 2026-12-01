#pragma once

// Board abstraction: everything that differs between Karabas Go / Mini / Mini G
// lives in src/board/board_*.c. The rest of the firmware must not use #if HW_ID.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "config.h"
#include "ft812.h"

#ifdef __cplusplus
extern "C" {
#endif

// the PD_N pin of the FT812 driven by the MCU, or FT_NO_RESET (driven by the FPGA)
uint8_t board_ft_reset_pin();

// straps read before the USB device starts (the descriptors depend on them), from main()
void board_detect();

// the UART of an ESP32 wired to the MCU (Go rev C): true and its pins, else false (also before
// board_detect())
bool board_esp32_uart(uint8_t *tx_pin, uint8_t *rx_pin);

// early gpio setup: unused mcu-fpga lines, peripheral reset lines (before I2C)
void board_init_pins();

// buttons, leds, joysticks, I2C io extender (after I2C is up)
void board_init_io();

// PIO-USB host D+/D- pin order (PIO_USB_PINOUT_*)
uint8_t board_usb_pinout();

// read on-board joystick ports (0 when the board has none)
void board_joy_read(uint16_t *left, uint16_t *right);

// pulse reset of the on-board peripherals that follow the core reset (ESP, MIDI)
void board_reset_peripherals();

// the board has a floppy connector (Karabas Go): F slots can be a physical drive
bool board_has_floppy();

// DSKCHG of the floppy connector (Go with the pin 34 hotfix): 1 changed / no disk, 0 disk in
// (only valid while the core selects the drive), -1 the board has no DSKCHG line
int board_fdd_chng();

bool btn_read(uint8_t num);
void led_write(uint8_t num, bool on);
// the LEDs held by a core (RPC SYS LED, the board test core): bit n of mask = LED n + 1 is held at bit n
// of on, led_write leaves it alone; mask 0 gives the LEDs back to the firmware (also at a core start)
void led_override(uint8_t mask, uint8_t on);

#ifdef __cplusplus
}
#endif
