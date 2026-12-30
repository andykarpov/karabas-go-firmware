#pragma once

#define HW_ID_GO 1
#define HW_ID_MINI 2
#define HW_ID_MINIG 3
#define HW_ID_NOTEBOOK 4 // karabas-notebook-pcb: the Mini G pins of the RP2040 and more devices on I2C

// HW_ID is set per board target in CMakeLists.txt
#ifndef HW_ID
#error "HW_ID is not defined, build a target of CMakeLists.txt"
#endif

#ifndef ENABLE_MSC
#define ENABLE_MSC 1
#endif

#ifndef BUILD_VER
#define BUILD_VER DEVBUILD
#endif

#define STRINGIZE(x) #x
#define STRINGIZE_VALUE_OF(x) STRINGIZE(x)

#if HW_ID==HW_ID_GO

#define HOST_PIN_DP   25

#define PIN_MCU_SPI_SCK 22 // sck
#define PIN_MCU_SPI_CS 21  // ss
#define PIN_MCU_SPI_RX 20 // miso
#define PIN_MCU_SPI_TX 23 // mosi

#define PIN_SD_SPI_SCK 9 
#define PIN_SD_SPI_CS 8 
#define PIN_SD_SPI_RX 11 
#define PIN_SD_SPI_TX 10 
#define SD_CS_PIN PIN_SD_SPI_CS

#define PIN_I2C_SDA 12 
#define PIN_I2C_SCL 13 

#define PIN_JOY_SCK 5 
#define PIN_JOY_DATA 6 
#define PIN_JOY_LOAD 4 
#define PIN_JOY_P7 1 

#define PIN_CONF_INIT_B 3 
#define PIN_CONF_PRG_B 16 
#define PIN_CONF_IO1 18 
#define PIN_CONF_CLK 17 
#define PIN_CONF_DONE 19 

#define PIN_FT_RESET 0     // TP9 - /FT_PD
#define PIN_MCU_SD2_CS 7  // TP11 - FPGA TP2 (M9)
#define PIN_MCU_FT_CS 15  // TP13 - FPGA TP3 (M10)

#define PIN_MCU_SPI_IO0 14 // TP12 - FPGA TP4 (M11)
#define PIN_MCU_SPI_IO1 2  // TP10 - FPGA TP1 (N9)

// DSKCHG (pin 34) of the floppy connector through the free gate of U18 (74LVC14), high = changed:
// a hotfix wire on TP15 (all revisions up to C), see board_go.c
#define PIN_FDD_CHNG 28

// rev C: UART0 of the ESP32-S3 (U30, its boot log / console), the third USB CDC (periph/esp32_uart).
// R100 10k pulls ESP32_RX up to the MCU's 3.3 V: the rev C strap (rev A/B: a bare pad, reads 0
// with the pull-down), board_detect(). GPIO27 takes ESP32 TXD0 through R99.
#define PIN_ESP32_TX 26 // MCU tx -> ESP32 RXD0
#define PIN_ESP32_RX 27 // MCU rx <- ESP32 TXD0

#define PIN_EXT_BTN1 0
#define PIN_EXT_BTN2 1
#define PIN_EXT_LED1 2
#define PIN_EXT_LED2 3

#elif HW_ID==HW_ID_MINI

#define HOST_PIN_DP   24

#define PIN_MCU_SPI_SCK 22 // sck
#define PIN_MCU_SPI_CS 21  // ss
#define PIN_MCU_SPI_RX 20 // miso
#define PIN_MCU_SPI_TX 23 // mosi

#define PIN_SD_SPI_SCK 2 
#define PIN_SD_SPI_CS 1 
#define PIN_SD_SPI_RX 0 
#define PIN_SD_SPI_TX 3 
#define SD_CS_PIN PIN_SD_SPI_CS

#define PIN_I2C_SDA 12 
#define PIN_I2C_SCL 13 

#define PIN_CONF_INIT_B 11 
#define PIN_CONF_PRG_B 19 
#define PIN_CONF_IO1 10 
#define PIN_CONF_CLK 9 
#define PIN_CONF_DONE 8 

#define PIN_MCU_SD2_CS 16 // io2 
#define PIN_MCU_FT_CS 17  // io3

#define PIN_MCU_SPI_IO0 14 // io0
#define PIN_MCU_SPI_IO1 15 // io1
#define PIN_MCU_SPI_IO4 18 // io4 (will be gone for 50MHz clock)

#define PIN_BTN1 4
#define PIN_BTN2 6
#define PIN_LED1 7
#define PIN_LED2 5

#elif HW_ID==HW_ID_MINIG || HW_ID==HW_ID_NOTEBOOK

#define HOST_PIN_DP   24

#define PIN_MCU_SPI_SCK 22 // sck
#define PIN_MCU_SPI_CS 21  // ss
#define PIN_MCU_SPI_RX 20 // miso
#define PIN_MCU_SPI_TX 23 // mosi

#define PIN_SD_SPI_SCK 2 
#define PIN_SD_SPI_CS 1 
#define PIN_SD_SPI_RX 0 
#define PIN_SD_SPI_TX 3 
#define SD_CS_PIN PIN_SD_SPI_CS

#define PIN_I2C_SDA 12 
#define PIN_I2C_SCL 13 

#define PIN_CONF_INIT_B 11 
#define PIN_CONF_PRG_B 19 
#define PIN_CONF_IO1 10 
#define PIN_CONF_CLK 9 
#define PIN_CONF_DONE 8 

#define PIN_MCU_SD2_CS 16 // io2 
#define PIN_MCU_FT_CS 17  // io3

#define PIN_MCU_SPI_IO0 14 // io0
#define PIN_MCU_SPI_IO1 15 // io1
#define PIN_MCU_SPI_IO4 18 // io4 (will be gone for 50MHz clock)
#define PIN_MCU_SPI_IO5 26 // io5

#define PIN_FT_RESET 27
#define PIN_MIDI_RESET 28
#define PIN_ESP_RESET 29

#define PIN_BTN1 4
#define PIN_BTN2 6
#define PIN_LED1 7
#define PIN_LED2 5

#endif // HW_ID

// MCU_IO4 (GPIO18 on Mini / Mini G) must stay an input: it carries the FT812 clock after the
// revF clock mod and is disconnected on Rev.G.

#define CORE_TYPE_BOOT 0x00
#define CORE_TYPE_OSD 0x01
#define CORE_TYPE_FILELOADER 0x02
#define CORE_TYPE_HIDDEN 0xff

#define CORE_OSD_TYPE_SWITCH 0x00        // drop-down like control to select a value from predifined options 
#define CORE_OSD_TYPE_NSWITCH 0x01       // non-volatile dropdown. the selected value is not stored on change
#define CORE_OSD_TYPE_TRIGGER 0x02       // sends a pulse while pressed. the value also is not stored anywhere
#define CORE_OSD_TYPE_HIDDEN 0x03        // hidden value 
#define CORE_OSD_TYPE_TEXT 0x04          // just a text line (32 characters wide)
#define CORE_OSD_TYPE_FILEMOUNTER 0x05   // mounts a selected file image as virtual drive (img_*)
#define CORE_OSD_TYPE_FILELOADER 0x06    // immediately transfer a selected file to the fpga side (ioctl_*)
#define CORE_OSD_TYPE_PAGE 0x07          // a page entry (M): opens the items of its page, a sub-menu
#define CORE_OSD_TYPE_SEPARATOR 0x08     // a line
#define CORE_OSD_TYPE_RADIO 0x09         // kgo2, in memory only: the row of one option of a radio switch
// the condition byte of an item (show_if / enable_if of make_core): shown / enabled when (the value
// of the condition item == the value) xor invert
#define CORE_OSD_COND_DISABLE 0x80       // else hide
#define CORE_OSD_COND_INVERT 0x40
#define CORE_OSD_COND_VALUE 0x3F

// osd item flags (the byte after the type in the core file)
#define CORE_OSD_FLAG_PHYS 0x01          // F item: can be a physical floppy drive (board_has_floppy)
#define CORE_OSD_FLAG_READONLY 0x02      // F item (kgo2): the image without writes
#define CORE_OSD_FLAG_AUTOLOAD 0x04      // FL item (kgo2): the file goes to the core at its start
#define CORE_OSD_FLAG_RADIO 0x08         // S item (kgo2): not a row, its options follow as CORE_OSD_TYPE_RADIO rows
#define CORE_OSD_NO_SWITCH 0xFF          // core_osd_t.sw of an item without a switch number (SYS SETVAL)

#define MAX_CORES 255 // cores_len is uint8_t
#define MAX_FILES 255
#define MAX_FILE_SLOTS 8
#define MAX_JOY_DRIVERS 255
#define MAX_OSD_ITEMS 64
#define MAX_OSD_ITEM_OPTIONS 16
#define CORE_OPT_NAMES_SIZE 2048 // the pool of the option names of a core (core_item_t)
#define CORE_OPT_NAME_MAX 16     // the longest option name kept
#define MAX_EEPROM_ITEMS 256
#define MAX_EEPROM_BANKS 4
#define NO_EEPROM_BANK 255

#define SORT_HASH_LEN 4
#define SORT_DIR_MARK '\x01' // hash[0] of a dir in the file browser: the dirs sort before the files
#define SORT_FILES_MAX 8000

#ifndef WAIT_SERIAL
#define WAIT_SERIAL 0
#endif


// debug output goes through src/diag/debug_out (one CDC writer, see there)
#include "diag/debug_out.h"

#ifdef __cplusplus
extern "C" {
#endif
// d_print: a string; d_println: an optional string and the line end; numbers through d_printf
#define d_print(s)     do { if (hw_setup.debug_enabled) debug_print(s); } while (0)
#define d_printf(...)  do { if (hw_setup.debug_enabled) debug_printf(__VA_ARGS__); } while (0)
#define d_println(...) do { if (hw_setup.debug_enabled) debug_println(__VA_OPT__(__VA_ARGS__,) NULL); } while (0)
#define d_flush()      do { if (hw_setup.debug_enabled) debug_flush(); } while (0)

#ifdef __cplusplus
}
#endif
