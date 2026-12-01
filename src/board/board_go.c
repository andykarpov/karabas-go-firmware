#include "config.h"

#if HW_ID == HW_ID_GO

#include "pca9536.h"
#include "input/sega.h"
#include <stdbool.h>
#include <stdint.h>
#include "pio_usb.h"
#include "board.h"
#include "main.h"
#include "periph/i2c_bus.h"

uint8_t board_ft_reset_pin() {
  return PIN_FT_RESET;
}

static bool has_extender = false;
static bool has_fdd_chng = false;
static bool has_esp32_uart = false;

// rev C: R100 (10k to the MCU's 3.3 V) holds ESP32_RX high against the internal pull-down;
// on rev A/B GPIO26 is a bare pad and reads 0. All reads must agree.
void board_detect() {
  bool up = true;
  pin_input_pulldown(PIN_ESP32_TX);
  for (uint8_t i = 0; i < 4 && up; i++) {
    busy_wait_us(50);
    up = gpio_get(PIN_ESP32_TX);
  }
  has_esp32_uart = up;
  // idle until periph/esp32_uart takes it: rev C keeps it high by R100, rev A/B low by the pull
  if (has_esp32_uart) pin_input(PIN_ESP32_TX);
}

bool board_esp32_uart(uint8_t *tx_pin, uint8_t *rx_pin) {
  if (!has_esp32_uart) return false;
  *tx_pin = PIN_ESP32_TX;
  *rx_pin = PIN_ESP32_RX;
  return true;
}

// The DSKCHG hotfix: pin 34 of the floppy connector -> U18 pin 5 (lifted off GND, 1k to VCC),
// U18 pin 6 -> TP15 (GPIO28). TP15 is a bare test point without it. The gate drives the pin,
// a bare pad follows the pull: if a read with the pull-up and one with the pull-down agree, the
// wire is there (whatever the level: a selected drive with a changed disk reads 1 on both).
static bool fdd_chng_detect() {
  bool driven = true;
  for (uint8_t i = 0; i < 4 && driven; i++) {
    pin_input_pullup(PIN_FDD_CHNG);
    busy_wait_us(50);
    bool up = gpio_get(PIN_FDD_CHNG);
    pin_input_pulldown(PIN_FDD_CHNG);
    busy_wait_us(50);
    bool down = gpio_get(PIN_FDD_CHNG);
    driven = up == down;
  }
  return driven; // the pin stays pulled down: a bare test point reads 0
}

void board_init_pins() {
  // unused MCU-FPGA pins (yet)
  pin_input(PIN_MCU_SPI_IO0);
  pin_input_pulldown(PIN_MCU_SPI_IO1); // v1 burst READY / v2 INT from the fpga (undriven reads as not ready / no interrupt)
  has_fdd_chng = fdd_chng_detect();
}

void board_init_io() {
  i2c_bus_lock();
  // a few tries: one failed probe would leave the buttons dead until the next reboot
  for (uint8_t i = 0; i < 5 && !has_extender; i++) {
    if (i) ms_delay(10);
    has_extender = pca9536_present();
  }
  if (!has_extender) {
    d_println("PCA9536 unavailable. Please check soldering.");
  } else {
    d_println("I2C PCA9536 extender detected");
  }

  if (has_extender) {
    // all four pins outputs driven high (LEDs off, active low), as the firmware on Arduino
    // had them: SparkFun's pinMode took INPUT_PULLUP for an output. A pressed button pulls
    // its pin low against the high output, and the input register reads it. As inputs with
    // the chip's 100k pull-ups the buttons were dead on the Go boards.
    pca9536_write(PIN_EXT_LED1, true);
    pca9536_write(PIN_EXT_LED2, true);
    pca9536_write(PIN_EXT_BTN1, true);
    pca9536_write(PIN_EXT_BTN2, true);
    pca9536_outputs(0x0F);
    uint8_t r[4];
    if (pca9536_regs(r)) {
      d_printf("PCA9536 in %02X out %02X pol %02X cfg %02X", r[0], r[1], r[2], r[3]); d_println();
    }
  }
  i2c_bus_unlock();

  sega_begin(PIN_JOY_SCK, PIN_JOY_LOAD, PIN_JOY_DATA, PIN_JOY_P7);

  d_println(has_fdd_chng ? "Floppy DSKCHG line on GPIO28" : "No floppy DSKCHG line");
  if (has_esp32_uart) d_println("Rev C: ESP32 UART on GPIO26 / GPIO27 (USB CDC 2)");
}

uint8_t board_usb_pinout() {
  return PIO_USB_PINOUT_DMDP;
}

void board_joy_read(uint16_t *left, uint16_t *right) {
  (*left) = sega_state(true);
  (*right) = sega_state(false);
}

void board_reset_peripherals() {
}

bool board_has_floppy() {
  return true;
}

int board_fdd_chng() {
  if (!has_fdd_chng) return -1;
  return gpio_get(PIN_FDD_CHNG) ? 1 : 0;
}

bool btn_read(uint8_t num) {
  if (!has_extender) return false;
  uint8_t levels;
  i2c_bus_lock();
  bool ok = pca9536_read(&levels);
  i2c_bus_unlock();
  if (!ok) {
    // a failed read is a released button: count them, log at most once a second
    static uint32_t errors = 0, logged = 0;
    errors++;
    if (ms_since(logged) >= 1000) {
      logged = ms_now();
      d_printf("PCA9536 read failed (%lu)", (unsigned long) errors); d_println();
    }
  }
  return ok && !((levels >> (num == 0 ? PIN_EXT_BTN1 : PIN_EXT_BTN2)) & 1);
}

static uint8_t led_ovr_mask = 0, led_ovr_on = 0;
static uint8_t led_fw_on = 0; // the last state the firmware wrote, put back when a core lets an LED go

void led_override(uint8_t mask, uint8_t on) {
  uint8_t changed = led_ovr_mask | (mask & 3);
  led_ovr_mask = mask & 3;
  led_ovr_on = on & 3;
  // the held LEDs at their state, the released ones back at the state of the firmware
  uint8_t fw = led_fw_on;
  for (uint8_t i = 0; i < 2; i++) if (changed & (1 << i)) led_write(i, (fw >> i) & 1);
}

void led_write(uint8_t num, bool on) {
  if (on) led_fw_on |= 1 << num; else led_fw_on &= ~(1 << num);
  if (led_ovr_mask & (1 << num)) on = (led_ovr_on >> num) & 1;
  if (!has_extender) return;
  i2c_bus_lock();
  pca9536_write(num == 0 ? PIN_EXT_LED1 : PIN_EXT_LED2, !on);
  i2c_bus_unlock();
}

#endif // HW_ID_GO
