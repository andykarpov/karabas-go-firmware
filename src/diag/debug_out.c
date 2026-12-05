#include "main.h"
#include "debug_out.h"
#include "hardware/sync.h"
#include "tusb.h"

#include <FreeRTOS.h>
#include <task.h>

static TaskHandle_t owner_task = NULL;

// all output, until the owner sends it (as much as the CDC fifo takes), and for everyone until
// a terminal opens the port: after a reboot the host needs a moment to bring the CDC port back, and the
// boot log (usb enumeration included) would be lost otherwise
// The buffer is on the heap while debug is on (debug_out_enable()): debug=0, the default, gives
// its 8 KB back once karabas.ini is read.
#define DEBUG_BUF_SIZE 8192

static uint8_t *debug_buf = NULL;
static volatile uint32_t debug_head = 0; // write position (producers, under the lock)
static volatile uint32_t debug_tail = 0; // read position (owner, under the lock)
static volatile uint32_t debug_dropped = 0;
static spin_lock_t *debug_lock;

// before main(), as the C++ static initializer it was: the boot log starts early
__attribute__((constructor)) static void debug_lock_init(void) {
  debug_lock = spin_lock_init(spin_lock_claim_unused(true));
}

void debug_out_enable(bool on) {
  uint8_t *b = on && !debug_buf ? malloc(DEBUG_BUF_SIZE) : NULL; // malloc not under the spinlock
  uint8_t *spare = b;
  uint32_t save = spin_lock_blocking(debug_lock);
  if (on && !debug_buf && b) {
    debug_buf = b;
    spare = NULL;
  } else if (!on) {
    spare = debug_buf; // with what it holds (debug=0: the boot log is dropped)
    debug_buf = NULL;
    debug_tail = debug_head;
  }
  spin_unlock(debug_lock, save);
  free(spare);
}

void debug_set_owner_task(void *task) {
  owner_task = (TaskHandle_t) task;
}

// a terminal has the port open
static bool port_open() {
  return tud_cdc_connected();
}

static bool is_owner() {
  if (__get_current_exception() != 0) return false; // never write to the CDC from an irq
  if (owner_task != NULL) return xTaskGetCurrentTaskHandle() == owner_task;
  return get_core_num() == 0;
}

static size_t debug_buffer(const uint8_t *data, size_t len) {
  uint32_t save = spin_lock_blocking(debug_lock);
  for (size_t i = 0; debug_buf && i < len; i++) {
    if (debug_head - debug_tail >= DEBUG_BUF_SIZE) {
      debug_dropped += len - i;
      break;
    }
    debug_buf[debug_head % DEBUG_BUF_SIZE] = data[i];
    debug_head++;
  }
  spin_unlock(debug_lock, save);
  return len;
}

// as much as the CDC fifo takes now: never waits, the rest goes out with the next call
void debug_drain() {
  if (!is_owner() || !port_open()) return;
  uint8_t chunk[64];
  bool sent = false;
  for (;;) {
    size_t room = tud_cdc_write_available();
    if (room > sizeof(chunk)) room = sizeof(chunk);
    size_t n = 0;
    uint32_t save = spin_lock_blocking(debug_lock);
    while (debug_buf && n < room && debug_tail != debug_head) {
      chunk[n++] = debug_buf[debug_tail % DEBUG_BUF_SIZE];
      debug_tail++;
    }
    spin_unlock(debug_lock, save);
    if (n == 0) break;
    tud_cdc_write(chunk, n);
    sent = true;
  }
  if (sent) tud_cdc_write_flush();
  static uint32_t reported_dropped = 0;
  if (debug_dropped != reported_dropped) {
    reported_dropped = debug_dropped;
    char b[64];
    int len = snprintf(b, sizeof(b), "[debug output buffer overflow, %lu bytes dropped]\r\n", (unsigned long) reported_dropped);
    debug_buffer((const uint8_t *) b, len); // goes out with the next drain
  }
}

// everything goes through the buffer; the owner sends what fits right away
void debug_write(const char *data, size_t len) {
  debug_buffer((const uint8_t *) data, len);
  debug_drain();
}

void debug_print(const char *s) {
  if (s) debug_write(s, strlen(s));
}

void debug_println(const char *s, ...) {
  debug_print(s);
  debug_write("\r\n", 2);
}

// a small buffer on the stack (any task may log), a longer line from the heap (the DIAG line)
void debug_vprintf(const char *fmt, va_list ap) {
  char buf[128];
  va_list ap2;
  va_copy(ap2, ap);
  int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  if (n >= 0 && (size_t) n < sizeof(buf)) {
    debug_write(buf, n);
  } else if (n > 0) {
    char *big = (char *) malloc(n + 1);
    if (big) {
      vsnprintf(big, n + 1, fmt, ap2);
      debug_write(big, n);
      free(big);
    }
  }
  va_end(ap2);
}

void debug_printf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  debug_vprintf(fmt, ap);
  va_end(ap);
}

void debug_flush() {
  debug_drain();
}
