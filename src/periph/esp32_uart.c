#include "esp32_uart.h"
#include <malloc.h>
#include "tusb.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "board/board.h"
#include "diag/debug_out.h"
#include "ms_time.h"
#include "storage/settings.h"
#include "dma_ring.h"
#include "esp32_uart.pio.h"

// RX: the rx state machine pushes a byte per word (bits 31..24), the data DMA channel copies it into
// a ring (a power of 2, aligned to its size: the write address wraps in hardware) and the control
// channel starts it again after every DMA_RING_LAP bytes, so the DMA never stops. APP counts the
// bytes written from the remaining transfer count (`dma_ring` of lib/common: the write address
// alone cannot tell a whole lap of the ring from no bytes) and sends the waiting ones to CDC 2.
// At most KEEP bytes wait (the oldest dropped), so after a long stall of APP (a core load, the
// ESP32 boots when the core lets its EN go) the newest KEEP bytes still come; APP must only not be
// overtaken while it copies, (RING - KEEP) bytes, ~1 s at 115200.
// TX: APP puts the bytes of CDC 2 into the joined TX FIFO (8 deep) as it has room.
// The bytes received while no terminal has CDC 2 open stay (the last KEEP): the boot log of the
// ESP32 is there when a terminal opens.

#define RING_BITS 14
#define RING_SIZE (1u << RING_BITS)
#define RING_MASK (RING_SIZE - 1)
#define KEEP (4 * 1024)
#define TX_FIFO_DEPTH 8
#define CDC_ITF 2
#define BAUD_DEFAULT 115200
#define BAUD_MIN 1200
#define BAUD_MAX 3000000

static bool active = false;
static PIO pio;
static uint sm_tx, sm_rx, off_tx, off_rx;
static int dma_data = -1, dma_ctrl = -1;
static uint8_t *ring;
static dma_ring_t rx;
static const uint32_t ring_count = DMA_RING_LAP; // the count the control channel writes back
static volatile uint32_t want_baud = BAUD_DEFAULT; // set by the USBD task (line coding)
static uint32_t cur_baud;
static uint32_t dropped; // the bytes dropped for a slow host

void esp32_uart_set_baud(uint32_t baud) {
  if (baud < BAUD_MIN) baud = BAUD_MIN;
  if (baud > BAUD_MAX) baud = BAUD_MAX;
  want_baud = baud;
}

// from the top: PIO-USB hard-claims channel 0 when it starts
static int claim_dma_top(void) {
  for (int ch = NUM_DMA_CHANNELS - 1; ch > 0; ch--) {
    if (!dma_channel_is_claimed(ch)) {
      dma_channel_claim(ch);
      return ch;
    }
  }
  return -1;
}

static float baud_div(uint32_t baud) {
  return (float) clock_get_hz(clk_sys) / (8.0f * (float) baud); // 8 PIO cycles per bit
}

static void release(void) {
  if (dma_ctrl >= 0) dma_channel_unclaim(dma_ctrl);
  if (dma_data >= 0) dma_channel_unclaim(dma_data);
  dma_ctrl = dma_data = -1;
}

void esp32_uart_begin(void) {
  uint8_t pin_tx, pin_rx;
  if (!board_esp32_uart(&pin_tx, &pin_rx)) return;

  ring = memalign(RING_SIZE, RING_SIZE);
  if (!ring) { d_println("ESP32 UART: no memory for the ring"); return; }
  // pio0: pio1 is all PIO-USB's; one state machine stays for fpga_serial
  if (!pio_claim_free_sm_and_add_program_for_gpio_range(&esp32_uart_tx_program, &pio, &sm_tx, &off_tx, pin_tx, 1, true)) {
    d_println("ESP32 UART: no free PIO state machine for tx");
    free(ring);
    return;
  }
  PIO pio_rx;
  if (!pio_claim_free_sm_and_add_program_for_gpio_range(&esp32_uart_rx_program, &pio_rx, &sm_rx, &off_rx, pin_rx, 1, true) ||
      pio_rx != pio) {
    d_println("ESP32 UART: no free PIO state machine for rx");
    pio_remove_program_and_unclaim_sm(&esp32_uart_tx_program, pio, sm_tx, off_tx);
    free(ring);
    return;
  }
  dma_data = claim_dma_top();
  dma_ctrl = claim_dma_top();
  if (dma_data < 0 || dma_ctrl < 0) {
    d_println("ESP32 UART: no free DMA channel");
    release();
    pio_remove_program_and_unclaim_sm(&esp32_uart_rx_program, pio, sm_rx, off_rx);
    pio_remove_program_and_unclaim_sm(&esp32_uart_tx_program, pio, sm_tx, off_tx);
    free(ring);
    return;
  }

  cur_baud = want_baud;
  esp32_uart_tx_program_init(pio, sm_tx, off_tx, pin_tx, baud_div(cur_baud));
  esp32_uart_rx_program_init(pio, sm_rx, off_rx, pin_rx, baud_div(cur_baud));

  // control: one word, ring_count -> the data channel's count, which starts it again
  dma_channel_config cc = dma_channel_get_default_config(dma_ctrl);
  channel_config_set_transfer_data_size(&cc, DMA_SIZE_32);
  channel_config_set_read_increment(&cc, false);
  channel_config_set_write_increment(&cc, false);
  dma_channel_configure(dma_ctrl, &cc, &dma_hw->ch[dma_data].al1_transfer_count_trig, &ring_count, 1, false);

  // data: the byte of the rx word -> the ring, a lap at a time, then the control channel
  dma_channel_config dc = dma_channel_get_default_config(dma_data);
  channel_config_set_transfer_data_size(&dc, DMA_SIZE_8);
  channel_config_set_read_increment(&dc, false);
  channel_config_set_write_increment(&dc, true);
  channel_config_set_ring(&dc, true, RING_BITS);
  channel_config_set_dreq(&dc, pio_get_dreq(pio, sm_rx, false));
  channel_config_set_chain_to(&dc, dma_ctrl);
  dma_ring_init(&rx, KEEP);
  dma_channel_configure(dma_data, &dc, ring, (const volatile uint8_t *) &pio->rxf[sm_rx] + 3, ring_count, true);

  active = true;
  d_printf("ESP32 UART: pio%u sm %u / %u, dma %d / %d, %lu baud", pio_get_index(pio), sm_tx, sm_rx,
           dma_data, dma_ctrl, (unsigned long) cur_baud);
  d_println();
}

static void rx_to_cdc(void) {
  // nobody reads, or the host is slow: the oldest bytes go (counted only for an open port)
  uint32_t lost = 0;
  uint32_t used = dma_ring_update(&rx, dma_hw->ch[dma_data].transfer_count, &lost);
  if (!tud_cdc_n_connected(CDC_ITF)) return;
  dropped += lost;
  while (used > 0) {
    uint32_t room = tud_cdc_n_write_available(CDC_ITF);
    if (room == 0) break;
    uint32_t rd = rx.rd & RING_MASK;
    uint32_t n = used;
    if (n > RING_SIZE - rd) n = RING_SIZE - rd; // to the end of the ring
    if (n > room) n = room;
    n = tud_cdc_n_write(CDC_ITF, ring + rd, n);
    if (n == 0) break;
    dma_ring_consume(&rx, n);
    used -= n;
  }
  tud_cdc_n_write_flush(CDC_ITF);
}

static void cdc_to_tx(void) {
  uint32_t room = TX_FIFO_DEPTH - pio_sm_get_tx_fifo_level(pio, sm_tx);
  if (room == 0 || tud_cdc_n_available(CDC_ITF) == 0) return;
  uint8_t buf[TX_FIFO_DEPTH];
  uint32_t n = tud_cdc_n_read(CDC_ITF, buf, room);
  for (uint32_t i = 0; i < n; i++) pio_sm_put(pio, sm_tx, buf[i]);
}

void esp32_uart_tick(void) {
  if (!active) return;
  uint32_t baud = want_baud;
  if (baud != cur_baud) {
    cur_baud = baud;
    float div = baud_div(baud);
    pio_sm_set_clkdiv(pio, sm_tx, div);
    pio_sm_set_clkdiv(pio, sm_rx, div);
    pio_clkdiv_restart_sm_mask(pio, (1u << sm_tx) | (1u << sm_rx));
  }
  rx_to_cdc();
  cdc_to_tx();
  static uint32_t dropped_logged = 0, logged_at = 0;
  if (dropped != dropped_logged && ms_since(logged_at) >= 1000) {
    dropped_logged = dropped;
    logged_at = ms_now();
    d_printf("ESP32 UART: %lu bytes dropped (CDC 2 slow)", (unsigned long) dropped); d_println();
  }
}
