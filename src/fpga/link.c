#include "main.h"
#include "diag/hang_diag.h"

#include <FreeRTOS.h>
#include <task.h>
#include <semphr.h>
#include "spi0_bus.h"

// MCU <-> FPGA link over SPI0 (docs/link_v2.md): one packet per chip select, the answers after a
// turnaround byte, INT (PIN_MCU_SPI_IO1, active high, pulled down) when the core has something
// to say. Its events are read by APP (link_poll -> link_v2_service).
//
// SPI0 is shared by several tasks (and the FT812 library), so every transfer holds the
// recursive spi bus lock.

static uint8_t link_freq = 0; // core spi frequency in MHz, 0 or 255 = default

// events from core1 (usb hid, ps/2: link_event_kind_t, idx, val) to core0. sized to survive a core load (a few seconds) without drops
#define SPI_EVENT_QUEUE_SIZE 512
static queue_t spi_event_queue;
static volatile uint32_t spi_queue_dropped = 0;


static SemaphoreHandle_t spi_bus_mutex = NULL;
// the task holding the bus and how deep: a nested lock is a counter, the mutex and the hang
// marks only at the outermost level (a take of a FreeRTOS mutex costs ~8 us, a frame ~3 us).
// Only the owner writes spi_bus_owner while holding the mutex, so a task finds itself there
// only if it holds the bus.
static volatile TaskHandle_t spi_bus_owner = NULL;
static uint32_t spi_bus_depth = 0;
static TaskHandle_t event_task = NULL;

void link_queue_init() {
  queue_init(&spi_event_queue, sizeof(queue_spi_t), SPI_EVENT_QUEUE_SIZE);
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

void link_set_event_task(void *task) {
  event_task = (TaskHandle_t) task;
}

// called once per main loop iteration: the events of the core, only when its INT is up
void link_poll() {
  link_v2_service();
}

void link_begin() {
  spi0_bus_init(PIN_MCU_SPI_SCK, PIN_MCU_SPI_TX, PIN_MCU_SPI_RX);
  // IO0 is not used by the link (the burst chip select of link v1): an input, pulled up so it
  // never floats
  pin_input_pullup(PIN_MCU_SPI_IO0);
}

void link_set_freq(uint8_t mhz) {
  link_freq = mhz;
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
  static uint32_t prev_spi_queue_dropped = 0;
  if (spi_queue_dropped != prev_spi_queue_dropped) {
    prev_spi_queue_dropped = spi_queue_dropped;
    d_printf("SPI event queue overflow, dropped: %lu", (unsigned long) spi_queue_dropped); d_println();
  }
}

static uint32_t link_hz() {
  // default (16 MHz) or custom spi freq from the core config
  return (link_freq == 0 || link_freq == 255) ? 16000000UL : link_freq * 1000000UL;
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
  // the core ends a packet when its chip select has been high for 8 of its clocks
  busy_wait_us_32(1);
  spi_bus_unlock();
}
