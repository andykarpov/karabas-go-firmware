/*
 Copyright (C) 2024 Andy Karpov <andy.karpov@gmail.com>

 Based on https://github.com/blazer82/FT81x_Arduino_Driver
 Copyright (c) 2020 Raphael Stäbler

 MIT License

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:
 
 The above copyright notice and this permission notice shall be included in all
 copies or substantial portions of the Software.
 
 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 SOFTWARE.
 */

// karabas: only the reset and the routing of the FT812 are left (the FT812 menu moved into the
// boot core).

#include "ft812.h"
#include "hardware/gpio.h"
#include "ms_time.h"

static ft_send_t send_cb;
static uint8_t ctrl_reg;
static uint8_t pin_cs, pin_reset;
static bool has_reset;

void ft_begin(ft_send_t send, uint8_t cs, uint8_t reset) {
  send_cb = send;
  pin_cs = cs;
  pin_reset = reset;
  has_reset = reset != FT_NO_RESET;
  gpio_init(pin_cs); gpio_set_dir(pin_cs, GPIO_OUT); gpio_put(pin_cs, 1);
  if (has_reset) {
    gpio_init(pin_reset); gpio_set_dir(pin_reset, GPIO_OUT); gpio_put(pin_reset, 1);
  }
}

void ft_spi(bool on) {
  ctrl_reg = (ctrl_reg & ~(1u << 0)) | (on ? 1u << 0 : 0);
  send_cb(ctrl_reg);
}

void ft_vga(bool on) {
  ctrl_reg = (ctrl_reg & ~(1u << 1)) | (on ? 1u << 1 : 0);
  send_cb(ctrl_reg);
}

void ft_reset(void) {
  ft_spi(true); // enable mcu-ft spi
  if (has_reset) {
    // hard reset by MCU side
    gpio_put(pin_reset, 0);
    ms_delay(10);
    gpio_put(pin_reset, 1);
  } else {
    // hard reset by FPGA side
    ctrl_reg |= 1u << 4;
    send_cb(ctrl_reg);
    ms_delay(10);
    ctrl_reg &= ~(1u << 4);
    send_cb(ctrl_reg);
  }
  ft_spi(false);
  ft_vga(false);
}
