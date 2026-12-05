// The device descriptors: CDC + CDC + MSC + MIDI under the ids and names of the arduino-pico firmware before
// (2e8a:000a, "Karabas" / "Go", the flash id as the serial), so the host sees the same device.
// CDC 0 (interface 0, Linux .../by-id/...-if00): the control port (AT+KARABAS, the log, DIAG; no core
// UART). CDC 1 (interface 2, ...-if02, "Karabas core serial"): the stream of the core UART
// (periph/serial_bridge: no AT parser, no log). Go rev C adds CDC 2 (interface 4, ...-if04, "Karabas
// ESP32 serial"): UART0 of the ESP32 (periph/esp32_uart); MSC moves to interface 6 there. The other
// boards keep the descriptor of two CDCs. USB MIDI ("Karabas MIDI": Audio Control + MIDI Streaming,
// the last interfaces, so the CDC / MSC numbers stay): the PC <-> PORT 2 of the core (usb/midi_device).
// bcdDevice 0x0101 with it: a host that keeps the descriptors by the ids reads them again.

#include <string.h>
#include "tusb.h"
#include "pico/unique_id.h"
#include "board/board.h"

#define USB_VID 0x2e8a
#define USB_PID 0x000a

static const tusb_desc_device_t desc_device = {
  .bLength            = sizeof(tusb_desc_device_t),
  .bDescriptorType    = TUSB_DESC_DEVICE,
  .bcdUSB             = 0x0200,
  .bDeviceClass       = TUSB_CLASS_MISC,
  .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
  .bDeviceProtocol    = MISC_PROTOCOL_IAD,
  .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
  .idVendor           = USB_VID,
  .idProduct          = USB_PID,
  .bcdDevice          = 0x0101,
  .iManufacturer      = 1,
  .iProduct           = 2,
  .iSerialNumber      = 3,
  .bNumConfigurations = 1,
};

const uint8_t *tud_descriptor_device_cb(void) {
  return (const uint8_t *) &desc_device;
}

enum { ITF_NUM_CDC = 0, ITF_NUM_CDC_DATA, ITF_NUM_CDC1, ITF_NUM_CDC1_DATA, ITF_NUM_MSC, ITF_NUM_MIDI, ITF_NUM_MIDI_STREAMING, ITF_NUM_TOTAL };
// rev C: CDC 2 before MSC
enum { ITF3_NUM_CDC2 = ITF_NUM_MSC, ITF3_NUM_CDC2_DATA, ITF3_NUM_MSC, ITF3_NUM_MIDI, ITF3_NUM_MIDI_STREAMING, ITF3_NUM_TOTAL };

#define EPNUM_CDC_NOTIF  0x81
#define EPNUM_CDC_OUT    0x02
#define EPNUM_CDC_IN     0x82
#define EPNUM_MSC_OUT    0x03
#define EPNUM_MSC_IN     0x83
#define EPNUM_CDC1_NOTIF 0x84
#define EPNUM_CDC1_OUT   0x05
#define EPNUM_CDC1_IN    0x85
#define EPNUM_CDC2_NOTIF 0x86
#define EPNUM_CDC2_OUT   0x07
#define EPNUM_CDC2_IN    0x87
#define EPNUM_MIDI_OUT   0x08
#define EPNUM_MIDI_IN    0x88

#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + 2 * TUD_CDC_DESC_LEN + TUD_MSC_DESC_LEN + TUD_MIDI_DESC_LEN)
#define CONFIG3_TOTAL_LEN (TUD_CONFIG_DESC_LEN + 3 * TUD_CDC_DESC_LEN + TUD_MSC_DESC_LEN + TUD_MIDI_DESC_LEN)

static const uint8_t desc_configuration[] = {
  TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 500),
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 0, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC1, 4, EPNUM_CDC1_NOTIF, 8, EPNUM_CDC1_OUT, EPNUM_CDC1_IN, 64),
  TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 0, EPNUM_MSC_OUT, EPNUM_MSC_IN, 64),
  TUD_MIDI_DESCRIPTOR(ITF_NUM_MIDI, 6, EPNUM_MIDI_OUT, EPNUM_MIDI_IN, 64),
};

static const uint8_t desc_configuration3[] = {
  TUD_CONFIG_DESCRIPTOR(1, ITF3_NUM_TOTAL, 0, CONFIG3_TOTAL_LEN, 0x00, 500),
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 0, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC1, 4, EPNUM_CDC1_NOTIF, 8, EPNUM_CDC1_OUT, EPNUM_CDC1_IN, 64),
  TUD_CDC_DESCRIPTOR(ITF3_NUM_CDC2, 5, EPNUM_CDC2_NOTIF, 8, EPNUM_CDC2_OUT, EPNUM_CDC2_IN, 64),
  TUD_MSC_DESCRIPTOR(ITF3_NUM_MSC, 0, EPNUM_MSC_OUT, EPNUM_MSC_IN, 64),
  TUD_MIDI_DESCRIPTOR(ITF3_NUM_MIDI, 6, EPNUM_MIDI_OUT, EPNUM_MIDI_IN, 64),
};

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
  (void) index;
  uint8_t tx, rx;
  return board_esp32_uart(&tx, &rx) ? desc_configuration3 : desc_configuration;
}

static const char *const strings[] = { NULL, "Karabas", "Go", NULL, "Karabas core serial", "Karabas ESP32 serial", "Karabas MIDI" };

static uint16_t desc_str[33];

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
  (void) langid;
  char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
  const char *str;
  size_t len;
  if (index == 0) {
    desc_str[1] = 0x0409;
    len = 1;
  } else {
    if (index == 3) {
      pico_get_unique_board_id_string(serial, sizeof(serial));
      str = serial;
    } else if (index < sizeof(strings) / sizeof(strings[0]) && strings[index]) {
      str = strings[index];
    } else {
      return NULL;
    }
    len = strlen(str);
    if (len > 32) len = 32;
    for (size_t i = 0; i < len; i++) desc_str[1 + i] = (uint8_t) str[i];
  }
  desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8) | (2 * len + 2));
  return desc_str;
}
