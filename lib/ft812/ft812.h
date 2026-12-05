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
#pragma once

// The FT812 of the boards, as far as the firmware still drives it: the chip select held high, the
// reset before a core (the cores that use the chip drive it themselves; the boot menu does not use
// it), and the routing bits of the FPGA (SYS SPI_CONTROL: MCU SPI to the chip, its VGA out).

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FT_NO_RESET 0xFF // no reset pin on the MCU: the FPGA drives PD_N (control bit 4)

typedef void (*ft_send_t)(uint8_t ctrl); // the control register of the FPGA (SYS SPI_CONTROL)

void ft_begin(ft_send_t send, uint8_t cs, uint8_t reset);
void ft_spi(bool on);  // the MCU SPI to the chip
void ft_vga(bool on);  // the VGA output of the chip
void ft_reset(void);   // a hard reset; the SPI and the VGA output off after it

#ifdef __cplusplus
}
#endif
