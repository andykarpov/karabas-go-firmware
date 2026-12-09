#include "i2c_dev.h"
#include <stdio.h>
#include <string.h>
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/error.h"
#include "pico/time.h"

static i2c_inst_t *bus = i2c0;
static unsigned sda_pin, scl_pin;
static uint32_t bus_hz = 400000;
static uint32_t byte_us = 50;
static i2c_dev_stats_t stats;
static i2c_dev_log_t log_cb = NULL;

// a bus that stays stuck is left alone for a while: every transfer fails at once meanwhile,
// so a dead bus does not eat the time of MATRIX (above APP) with timeouts and bus clears
#define STUCK_BACKOFF_MS 1000
static bool is_stuck = false;
static absolute_time_t stuck_until;

// The time of a transfer is wall time, and the task that runs it may lose the CPU to a task
// above it meanwhile (USBD with the SD card in MSC mode, INPUT, MATRIX): the 16 byte FIFO goes
// on alone for a while, then the bus waits (SCL held low by us) until the task is back. A
// timeout ends the transfer without a STOP, so it must not go off for a wait like that: 20 ms
// for the preemption, plus twice the time of the bytes (9 clocks each), as a device may
// stretch the clock a little.
#define TIMEOUT_BASE_US 20000

static uint32_t timeout_us(size_t len) {
  return TIMEOUT_BASE_US + byte_us * (uint32_t) len;
}

static void log_msg(const char *msg) {
  if (log_cb) log_cb(msg);
}

static void block_init(void) {
  uint32_t real = i2c_init(bus, bus_hz);
  byte_us = 2 * 9 * 1000000u / (real ? real : bus_hz) + 1;
  gpio_set_function(sda_pin, GPIO_FUNC_I2C);
  gpio_set_function(scl_pin, GPIO_FUNC_I2C);
  gpio_pull_up(sda_pin);
  gpio_pull_up(scl_pin);
}

// open drain by hand: low = output 0, high = input (the pull-ups)
static void line(unsigned pin, bool high) {
  gpio_set_dir(pin, high ? GPIO_IN : GPIO_OUT);
}

// a released SCL that a device stretches: wait for it, 1 ms at most
static bool scl_released(void) {
  absolute_time_t until = make_timeout_time_us(1000);
  while (!gpio_get(scl_pin)) {
    if (time_reached(until)) return false;
  }
  return true;
}

static void pins_to_sio(void) {
  gpio_init(sda_pin); // SIO, input, output value 0
  gpio_init(scl_pin);
  gpio_pull_up(sda_pin);
  gpio_pull_up(scl_pin);
  busy_wait_us(10);
}

// The bus clear of the I2C specification (3.1.16): a device that lost its master in the
// middle of a byte (a reset of the MCU, a transfer cut by a timeout) holds SDA low, waiting
// for the clocks of the rest of its byte. A watchdog reboot of the MCU does not reset it,
// only the power. Clocks until SDA is high, then a START and a STOP: the START puts every
// device back to waiting for its address (a device that sends a byte lets SDA go for a 1 bit
// only: without the START the next clock would bring its next bit, maybe a 0, and the STOP
// would not be one), the STOP to idle. Up to 9 clocks a pass, 3 passes. The pins are SIO.
// Returns the clocks given, or -1 if SDA stays low (or SCL is held low).
static int bus_clear(void) {
  int clocks = 0;
  if (!scl_released()) return -1;
  for (int pass = 0; pass < 3; pass++) {
    for (int i = 0; i < 9 && !gpio_get(sda_pin); i++) {
      line(scl_pin, false);
      busy_wait_us(5);
      line(scl_pin, true);
      if (!scl_released()) return -1;
      busy_wait_us(5);
      clocks++;
    }
    if (!gpio_get(sda_pin)) continue;
    // START: SDA low while SCL is high
    line(sda_pin, false);
    busy_wait_us(5);
    line(scl_pin, false);
    busy_wait_us(5);
    line(scl_pin, true);
    if (!scl_released()) return -1;
    busy_wait_us(5);
    // STOP: SDA high while SCL is high
    line(sda_pin, true);
    busy_wait_us(10);
    if (gpio_get(sda_pin) && gpio_get(scl_pin)) return clocks;
  }
  return -1;
}

// the block reset (its state of a cut transfer goes) and the bus cleared
static void recover(const char *why) {
  stats.recoveries++;
  i2c_deinit(bus);
  pins_to_sio();
  int clocks = bus_clear();
  block_init();
  char msg[96];
  if (clocks < 0) {
    stats.stuck++;
    stuck_until = make_timeout_time_ms(STUCK_BACKOFF_MS);
    if (!is_stuck) {
      is_stuck = true;
      snprintf(msg, sizeof(msg), "I2C: %s, the bus stays stuck (a device holds SDA / SCL low)", why);
      log_msg(msg);
    }
    return;
  }
  if (is_stuck) {
    is_stuck = false;
    snprintf(msg, sizeof(msg), "I2C: the bus is free again (%d clocks)", clocks);
  } else {
    snprintf(msg, sizeof(msg), "I2C: %s, the bus reset (%d clocks)", why, clocks);
  }
  log_msg(msg);
}

// SDA held low when the bus should be idle: the block has ended its transfer first (after a
// NAK the read of the pico-sdk returns before the STOP is out), then two looks 20 us apart
static bool sda_held_low(void) {
  absolute_time_t until = make_timeout_time_us(4 * byte_us);
  while (bus->hw->status & I2C_IC_STATUS_MST_ACTIVITY_BITS) {
    if (time_reached(until)) break;
  }
  if (gpio_get(sda_pin)) return false;
  busy_wait_us(20);
  return !gpio_get(sda_pin);
}

// a stuck bus is not touched until its back-off is over
static bool may_transfer(void) {
  return !is_stuck || time_reached(stuck_until);
}

// a transfer that did not go: a timeout leaves the block in the middle of it, and a device
// that holds SDA low blocks every later one: both are recovered at once
static bool result(int r, size_t len, bool count) {
  if (r == (int) len) {
    if (is_stuck) { // the back-off was over and the bus came back
      is_stuck = false;
      log_msg("I2C: the bus is free again");
    }
    return true;
  }
  if (count) stats.errors++;
  if (r == PICO_ERROR_TIMEOUT) {
    stats.timeouts++;
    recover("a transfer timed out");
  } else if (is_stuck || sda_held_low()) {
    recover("SDA held low");
  }
  return false;
}

void i2c_dev_begin(unsigned sda, unsigned scl, uint32_t hz) {
  sda_pin = sda;
  scl_pin = scl;
  bus_hz = hz;
  bus = ((sda >> 1) & 1) ? i2c1 : i2c0;
  // a device cut off by the reboot of the MCU in the middle of a transfer still holds the bus
  pins_to_sio();
  busy_wait_us(10);
  if (!gpio_get(sda) || !gpio_get(scl)) {
    stats.at_start = true;
    stats.at_start_clocks = (int8_t) bus_clear();
    if (stats.at_start_clocks < 0) {
      stats.stuck++;
      is_stuck = true;
      stuck_until = make_timeout_time_ms(STUCK_BACKOFF_MS);
    }
  }
  block_init();
}

void i2c_dev_set_log(i2c_dev_log_t log) {
  log_cb = log;
}

void i2c_dev_get_stats(i2c_dev_stats_t *s) {
  *s = stats;
}

void i2c_dev_lines(bool *sda, bool *scl) {
  *sda = gpio_get(sda_pin);
  *scl = gpio_get(scl_pin);
}

// the cut read by hand (the block does not leave a device in the middle of a byte for sure: a
// read without a STOP ended with the line free): 100 kHz on the SIO pins
static void bb_clock_high(void) {
  line(scl_pin, true);
  scl_released();
  busy_wait_us(5);
}

static void bb_clock_low(void) {
  line(scl_pin, false);
  busy_wait_us(5);
}

static void bb_start(void) { // SCL and SDA high before
  line(sda_pin, false);
  busy_wait_us(5);
  bb_clock_low();
}

// SCL low before and after; true if acked
static bool bb_write(uint8_t b) {
  for (int i = 7; i >= 0; i--) {
    line(sda_pin, (b >> i) & 1);
    busy_wait_us(1);
    bb_clock_high();
    bb_clock_low();
  }
  line(sda_pin, true);
  busy_wait_us(1);
  bb_clock_high();
  bool ack = !gpio_get(sda_pin);
  bb_clock_low();
  return ack;
}

bool i2c_dev_cut_read(uint8_t addr, uint8_t reg) {
  i2c_deinit(bus);
  pins_to_sio();
  bool ok = gpio_get(sda_pin) && gpio_get(scl_pin);
  if (ok) {
    bb_start();
    ok = bb_write((uint8_t) (addr << 1)) && bb_write(reg);
    // a repeated start, the address to read
    line(sda_pin, true);
    busy_wait_us(1);
    bb_clock_high();
    bb_start();
    ok = ok && bb_write((uint8_t) (addr << 1 | 1));
    if (ok) {
      for (int i = 0; i < 8; i++) { // the first byte
        bb_clock_high();
        bb_clock_low();
      }
      line(sda_pin, false); // acked: the device goes on with the next byte
      busy_wait_us(1);
      bb_clock_high();
      bb_clock_low();
      line(sda_pin, true); // its first bit is on SDA now
      busy_wait_us(5);
    }
    line(scl_pin, true); // let go of SCL, as a reset of the MCU does
    busy_wait_us(20);
  }
  bool held = ok && !gpio_get(sda_pin);
  block_init();
  return held;
}

bool i2c_dev_probe(uint8_t addr) {
  if (!may_transfer()) return false;
  uint8_t b;
  // a device that is not there is no error
  return result(i2c_read_timeout_us(bus, addr, &b, 1, false, timeout_us(1)), 1, false);
}

static bool write(uint8_t addr, const uint8_t *data, size_t len, bool count) {
  if (!may_transfer()) return false;
  return result(i2c_write_timeout_us(bus, addr, data, len, false, timeout_us(len)), len, count);
}

static bool read_reg(uint8_t addr, uint8_t reg, uint8_t *data, size_t len, bool count) {
  if (!may_transfer()) return false;
  if (!result(i2c_write_timeout_us(bus, addr, &reg, 1, true, timeout_us(1)), 1, count)) return false;
  return result(i2c_read_timeout_us(bus, addr, data, len, false, timeout_us(len)), len, count);
}

bool i2c_dev_write(uint8_t addr, const uint8_t *data, size_t len) {
  return write(addr, data, len, true);
}

bool i2c_dev_read(uint8_t addr, uint8_t *data, size_t len) {
  if (!may_transfer()) return false;
  return result(i2c_read_timeout_us(bus, addr, data, len, false, timeout_us(len)), len, true);
}

bool i2c_dev_write_reg(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len) {
  uint8_t buf[32];
  if (len > sizeof(buf) - 1) return false;
  buf[0] = reg;
  memcpy(buf + 1, data, len);
  return write(addr, buf, len + 1, true);
}

bool i2c_dev_read_reg(uint8_t addr, uint8_t reg, uint8_t *data, size_t len) {
  return read_reg(addr, reg, data, len, true);
}

bool i2c_dev_probe_write(uint8_t addr, const uint8_t *data, size_t len) {
  return write(addr, data, len, false);
}

bool i2c_dev_probe_reg(uint8_t addr, uint8_t reg, uint8_t *data) {
  return read_reg(addr, reg, data, 1, false);
}
