#include "main.h"
#include "diag/hang_diag.h"

#include <FreeRTOS.h>
#include <task.h>
#include <semphr.h>
#include "spi0_bus.h"

// MCU <-> FPGA link over SPI0: 3-byte frames (cmd, addr, data). The FPGA answers
// with its own frame in the same transfer; non-zero answers go to registered handlers.
//
// SPI0 is shared by several tasks (and the FT812 library), so every transfer holds the
// recursive spi bus lock. Incoming commands are always handled in the dispatch task (APP):
// frames received by other tasks are queued and handled by link_dispatch_pending().

static uint8_t link_freq = 0; // core spi frequency in MHz, 0 or 255 = default
static uint8_t link_ver = 1;  // the MCU link of the loaded core: 1 frames, 2 packets (docs/link_v2.md)
static volatile uint32_t link_v1_dropped = 0; // v1 frames not sent to a v2 core
static uint32_t v1_dropped_seen = 0;          // the count link_report_drops logged last
static bool link_rx_enabled = true;
static link_handler_t handlers[256] = { NULL };

// events from core1 (usb hid, ps/2: link_event_kind_t, idx, val) to core0. sized to survive a core load (a few seconds) without drops
#define SPI_EVENT_QUEUE_SIZE 512
static queue_t spi_event_queue;
static volatile uint32_t spi_queue_dropped = 0;

// All incoming frames, published in wire order while holding the SPI mutex.
#define LINK_RX_QUEUE_SIZE 256
static queue_t link_rx_queue;
static volatile uint32_t link_rx_dropped = 0;

static volatile uint32_t link_tx_frames = 0; // frames sent by any task, for link_poll

static uint16_t debug_address = 0;
static uint16_t debug_data = 0;

static SemaphoreHandle_t spi_bus_mutex = NULL;
// the task holding the bus and how deep: a nested lock is a counter, the mutex and the hang
// marks only at the outermost level (a take of a FreeRTOS mutex costs ~8 us, a frame ~3 us).
// Only the owner writes spi_bus_owner while holding the mutex, so a task finds itself there
// only if it holds the bus.
static volatile TaskHandle_t spi_bus_owner = NULL;
static uint32_t spi_bus_depth = 0;
static TaskHandle_t dispatch_task = NULL;
static TaskHandle_t event_task = NULL;

void link_queue_init() {
  queue_init(&spi_event_queue, sizeof(queue_spi_t), SPI_EVENT_QUEUE_SIZE);
  queue_init(&link_rx_queue, sizeof(queue_spi_t), LINK_RX_QUEUE_SIZE);
}

void link_os_init() {
  spi_bus_mutex = xSemaphoreCreateMutex();
}

void spi_bus_lock() {
  if (!spi_bus_mutex) return;
  TaskHandle_t self = xTaskGetCurrentTaskHandle();
  if (spi_bus_owner == self) {
    spi_bus_depth++;
    return;
  }
  hang_lock_wait(HANG_LOCK_SPI);
  xSemaphoreTake(spi_bus_mutex, portMAX_DELAY);
  spi_bus_owner = self;
  spi_bus_depth = 1;
  hang_lock_held(HANG_LOCK_SPI);
}

void spi_bus_unlock() {
  if (!spi_bus_mutex) return;
  if (--spi_bus_depth) return;
  spi_bus_owner = NULL;
  hang_lock_free(HANG_LOCK_SPI, false);
  xSemaphoreGive(spi_bus_mutex);
}

// hooks called by lib/ft812 around its own SPI0 transactions
void ft812_bus_lock(void) { spi_bus_lock(); }
void ft812_bus_unlock(void) { spi_bus_unlock(); }
// and by lib/osd around a redraw
void osd_bus_lock(void) { spi_bus_lock(); }
void osd_bus_unlock(void) { spi_bus_unlock(); }

void link_set_dispatch_task(void *task) {
  dispatch_task = (TaskHandle_t) task;
}

void link_set_event_task(void *task) {
  event_task = (TaskHandle_t) task;
}

static inline bool in_dispatch_context() {
  return dispatch_task == NULL || xTaskGetCurrentTaskHandle() == dispatch_task;
}

// The fpga can only answer inside a transfer started by the MCU. Called once per main loop
// iteration: if nothing at all was sent since the previous call, send a NOP so the fpga gets
// a chance to deliver its commands (uart, rtc, matrix, flashboot, ...).
void link_poll() {
  if (link_ver == 2) {
    link_v2_service(); // only when INT is up: no traffic otherwise
    return;
  }
  static uint32_t seen = 0;
  if (link_tx_frames == seen) {
    spi_send(CMD_NOP, 0, 0);
  }
  seen = link_tx_frames;
}

// handle frames received by other tasks, called by the dispatch task
void link_dispatch_pending() {
  queue_spi_t packet;
  while (queue_try_remove(&link_rx_queue, &packet)) {
    process_in_cmd(packet.cmd, packet.addr, packet.data);
  }
}

static void on_debug_address(uint8_t addr, uint8_t data) {
  uint16_t val = addr*256+data;
  if (val != debug_address) { debug_address = val; d_printf("Debug Address: %04x", debug_address); d_println(); }
}

static void on_debug_data(uint8_t addr, uint8_t data) {
  uint16_t val = addr*256+data;
  if (val != debug_data) { debug_data = val; d_printf("Debug Data: %04x", debug_data); d_println(); }
}

void link_begin() {
  spi0_bus_init(PIN_MCU_SPI_SCK, PIN_MCU_SPI_TX, PIN_MCU_SPI_RX);

  link_on(CMD_DEBUG_ADDRESS, on_debug_address);
  link_on(CMD_DEBUG_DATA, on_debug_data);
}

void link_on(uint8_t cmd, link_handler_t handler) {
  handlers[cmd] = handler;
}

void link_set_freq(uint8_t mhz) {
  link_freq = mhz;
}

void link_set_rx_enabled(bool enabled) {
  link_rx_enabled = enabled;
  if (!enabled) {
    // frames from the previous core must not reach the next one
    queue_spi_t packet;
    while (queue_try_remove(&link_rx_queue, &packet)) {}
  }
}

void process_in_cmd(uint8_t cmd, uint8_t addr, uint8_t data) {
  if (handlers[cmd] != NULL) {
    handlers[cmd](addr, data);
  }
}

void link_event_push(uint8_t kind, uint8_t idx, uint8_t val) {
  queue_spi_t packet;
  packet.cmd = kind;
  packet.addr = idx;
  packet.data = val;
  if (!queue_try_add(&spi_event_queue, &packet)) {
    spi_queue_dropped++;
    return;
  }
  // wake the input task (called from core1 tasks, core0 tasks and the ps/2 repeat alarm irq)
  if (event_task) {
    if (portCHECK_IF_IN_ISR()) {
      BaseType_t woken = pdFALSE;
      vTaskNotifyGiveFromISR(event_task, &woken);
      portYIELD_FROM_ISR(woken);
    } else {
      xTaskNotifyGive(event_task);
    }
  }
}

bool link_queue_pop(queue_spi_t *packet) {
  return queue_try_remove(&spi_event_queue, packet);
}

void link_report_drops() {
  static uint32_t v1_drop_ms = 0;
  if (link_v1_dropped != v1_dropped_seen && ms_since(v1_drop_ms) >= 5000) {
    v1_dropped_seen = link_v1_dropped;
    v1_drop_ms = ms_now();
    d_printf("Link v2: %lu v1 frames not sent", (unsigned long) link_v1_dropped); d_println();
  }
  static uint32_t prev_spi_queue_dropped = 0;
  if (spi_queue_dropped != prev_spi_queue_dropped) {
    prev_spi_queue_dropped = spi_queue_dropped;
    d_printf("SPI event queue overflow, dropped: %lu", (unsigned long) spi_queue_dropped); d_println();
  }
  static uint32_t prev_link_rx_dropped = 0;
  if (link_rx_dropped != prev_link_rx_dropped) {
    prev_link_rx_dropped = link_rx_dropped;
    d_printf("FPGA rx queue overflow, dropped: %lu", (unsigned long) link_rx_dropped); d_println();
  }
}

static uint32_t link_hz() {
  // default (16 MHz) or custom spi freq from the core config
  return (link_freq == 0 || link_freq == 255) ? 16000000UL : link_freq * 1000000UL;
}

// one classic frame: send cmd/addr/data, receive the fpga's frame of the same transfer
static void spi_xfer(uint8_t cmd, uint8_t addr, uint8_t data, uint8_t rx[3]) {
  spi_bus_lock();
  spi0_bus_clock(link_hz());
  // one 3-byte transfer keeps the SPI FIFO busy instead of 3 separate blocking calls
  const uint8_t tx[3] = {cmd, addr, data};
  gpio_put(PIN_MCU_SPI_CS, 0);
  spi0_bus_xfer(tx, rx, 3);
  gpio_put(PIN_MCU_SPI_CS, 1);
  link_tx_frames++;
  spi_bus_unlock();
}

void spi_send(uint8_t cmd, uint8_t addr, uint8_t data) {
  if (link_ver == 2) {
    // a core of link v2 takes no frames: a caller of link_api that has no v2 command ends up here
    // (counted, logged as "v1 frames not sent")
    link_v1_dropped++;
    return;
  }
  {
    // The transfer AND publication of its reply are one ordered operation.
    // Unlocking between them lets another task receive and dispatch frame B
    // before frame A. For printers this can reorder DATA and status requests;
    // multi-frame sector commands also depend on wire order.
    spi_bus_lock();
    uint8_t rx[3];
    spi_xfer(cmd, addr, data, rx); // recursive lock; outer guard stays held
    if ((rx[0] > 0) && link_rx_enabled) {
      queue_spi_t packet = { rx[0], rx[1], rx[2] };
      if (!queue_try_add(&link_rx_queue, &packet)) link_rx_dropped++;
    }
    spi_bus_unlock();
  }
  // APP must use the same FIFO as other tasks: direct dispatch could overtake
  // earlier replies. Run handlers outside this lock because they may use I2C
  // or SPI themselves (a caller's own outer spi_bus_lock() still applies).
  if (in_dispatch_context()) link_dispatch_pending();
}

// multi-byte values are sent as consecutive addr 0..n-1, least significant byte first
static void spi_send_le(uint8_t cmd, uint64_t data, uint8_t len) {
  spi_bus_lock(); // keep the bytes of one value together
  for (uint8_t i=0; i<len; i++) {
    spi_send(cmd, i, (uint8_t)(data >> (8*i)));
  }
  spi_bus_unlock();
}

void spi_send16(uint8_t cmd, uint16_t data) { spi_send_le(cmd, data, 2); }
void spi_send24(uint8_t cmd, uint32_t data) { spi_send_le(cmd, data, 3); }
void spi_send32(uint8_t cmd, uint32_t data) { spi_send_le(cmd, data, 4); }
void spi_send64(uint8_t cmd, uint64_t data) { spi_send_le(cmd, data, 8); }

//--------------------------------------------------------------------------------------------
// Burst transfers (docs/burst_protocol.md): a second chip select, a 5-byte header (type +
// 32-bit address) and up to BURST_MAX_LEN data bytes back to back. Used only when the loaded
// core announced support in its CMD_CAPS answer.

#define CAPS_BURST_WRITE 0x01
#define CAPS_BURST_READY 0x02
#define CAPS_QUERY_POLLS 16 // queue-based cores keep a few NOPs queued ahead of the answer
#define BURST_READY_TIMEOUT_US 100000
#define CAPS_READY_TIMEOUT_MS 100 // how long a core load waits for the answer of the core

static uint8_t burst_caps = 0;
static uint8_t burst_mhz = 0;
static uint8_t core_caps = 0;

void link_burst_reset() {
  burst_caps = 0;
  burst_mhz = 0;
  core_caps = 0;
  pin_input_pullup(PIN_BURST_CS); // only driven for cores that support bursts; idle high, so
                                       // the burst receiver of a core never sees a floating chip select
}

bool link_caps_query() {
  spi_bus_lock();
  uint8_t rx[3] = {0, 0, 0};
  // The answer also tells that the core is running: after CONF_DONE its link may still be in
  // reset (a pll that has not locked yet, LCK_cycle:NoWait), and the frames sent then are lost.
  // So the query (protocol version 1) and its polls go again until the core answers; the answer
  // comes in the reply bytes of a later transfer. Old cores never answer: they cost the timeout.
  uint32_t timer = ms_now();
  timer = ms_now();
  uint32_t tries = 0;
  do {
    tries++;
    spi_xfer(CMD_CAPS, 0x00, 0x01, rx);
    for (uint8_t i=0; i<CAPS_QUERY_POLLS && rx[0] != CMD_CAPS; i++) {
      spi_xfer(CMD_NOP, 0, 0, rx);
    }
  } while (rx[0] != CMD_CAPS && ms_since(timer) < CAPS_READY_TIMEOUT_MS);

  if (rx[0] != CMD_CAPS) {
    d_printf("FPGA caps: no answer in %lu ms (classic link)", (unsigned long) ms_since(timer)); d_println();
    spi_bus_unlock();
    return false;
  }
  d_printf("FPGA caps: %02x, burst max %u MHz, core answered after %lu ms (%lu queries)", rx[1], rx[2],
    (unsigned long) ms_since(timer), (unsigned long) tries); d_println();
  core_caps = rx[1];
  burst_caps = rx[1];
  burst_mhz = rx[2];
  if (burst_caps & CAPS_BURST_WRITE) {
    pin_output(PIN_BURST_CS);
    gpio_put(PIN_BURST_CS, 1);
  }
  spi_bus_unlock();
  return true;
}

uint8_t link_core_caps() {
  return core_caps;
}

bool link_burst_available() {
  return (burst_caps & CAPS_BURST_WRITE) != 0;
}

static bool burst_wait_ready() {
  if (!(burst_caps & CAPS_BURST_READY)) return true;
  uint32_t start = time_us_32();
  while (!gpio_get(PIN_BURST_READY)) {
    if (time_us_32() - start >= BURST_READY_TIMEOUT_US) return false;
  }
  return true;
}

size_t link_burst_write(uint8_t type, uint32_t addr, const uint8_t *data, size_t len) {
  if (!link_burst_available()) return 0;
  spi_bus_lock();
  spi0_bus_clock(burst_mhz ? burst_mhz * 1000000UL : link_hz());
  size_t sent = 0;
  while (sent < len) {
    size_t n = len - sent;
    if (n > BURST_MAX_LEN) n = BURST_MAX_LEN;
    if (!burst_wait_ready()) {
      d_println("Burst: fpga not ready, falling back to classic frames");
      break;
    }
    uint32_t a = addr + sent;
    const uint8_t hdr[5] = { type, (uint8_t)(a >> 24), (uint8_t)(a >> 16), (uint8_t)(a >> 8), (uint8_t) a };
    gpio_put(PIN_BURST_CS, 0);
    spi0_bus_xfer(hdr, NULL, sizeof(hdr));
    spi0_bus_xfer(data + sent, NULL, n);
    gpio_put(PIN_BURST_CS, 1);
    link_tx_frames++;
    sent += n;
  }
  spi_bus_unlock();
  return sent;
}

void link_write_data(uint8_t data_cmd, uint8_t bank_cmd, uint32_t addr, const uint8_t *buf, size_t len) {
  spi_bus_lock();
  size_t done = link_burst_write(data_cmd, addr, buf, len);
  for (size_t j = done; j < len; j++) {
    uint32_t a = addr + j;
    if (j == done || a % 256 == 0) spi_send24(bank_cmd, a >> 8);
    spi_send(data_cmd, (uint8_t) a, buf[j]);
  }
  spi_bus_unlock();
}

//--------------------------------------------------------------------------------------------
// Link v2 (docs/link_v2.md): one packet per chip select, the answers after a turnaround byte,
// INT (PIN_MCU_SPI_IO1, active high, pulled down) when the core has something to say.

void link_select(uint8_t version) {
  link_ver = version == 2 ? 2 : 1;
  link_v1_dropped = 0; // the count is per core
  v1_dropped_seen = 0;
  d_printf("MCU link v%u", link_ver); d_println();
}

uint8_t link_version(void) {
  return link_ver;
}

bool link2_int(void) {
  return gpio_get(PIN_MCU_SPI_IO1);
}

void link2_xfer(const uint8_t *tx, size_t txlen, uint8_t *rx, size_t rxlen) {
  link2_xfer2(tx, txlen, NULL, 0, rx, rxlen);
}

void link2_xfer2(const uint8_t *tx, size_t txlen, const uint8_t *tx2, size_t tx2len, uint8_t *rx, size_t rxlen) {
  static const uint8_t zeros[64] = { 0 };
  spi_bus_lock();
  spi0_bus_clock(link_hz());
  gpio_put(PIN_MCU_SPI_CS, 0);
  spi0_bus_xfer(tx, NULL, txlen);
  if (tx2len > 0) spi0_bus_xfer(tx2, NULL, tx2len);
  while (rxlen > 0) {
    size_t n = rxlen < sizeof(zeros) ? rxlen : sizeof(zeros);
    spi0_bus_xfer(zeros, rx, n);
    rx += n;
    rxlen -= n;
  }
  gpio_put(PIN_MCU_SPI_CS, 1);
  link_tx_frames++;
  // the core ends a packet when its chip select has been high for 8 of its clocks
  busy_wait_us_32(1);
  spi_bus_unlock();
}
