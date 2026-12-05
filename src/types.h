#pragma once

#include "config.h"
#include "ff.h"
#include "matrix_style.h"

typedef struct {
	uint8_t cmd;
	uint8_t addr;
    uint8_t data;
} queue_spi_t;

typedef struct {
	char id[32+1];
	char name[32+1];
	char filename[32+1];
	char build[8+1];
	uint8_t order;
	bool visible;
	uint8_t type;
} core_list_item_t;

typedef struct {
	bool is_mounted;
	bool is_autoload;
	char ext[256];
	char dir[256];
	char filename[256];
	bool readonly;            // kgo2 "readonly": the image is never written (CORE_OSD_FLAG_READONLY)
	bool wp;                  // the mounted image is write protected (readonly, or a read only file)
	bool sd2;                 // kgo2 "sd2": the slot has the second SD card too (lib/common/two_disks.h)
	FIL *file;                // the open image (malloc'ed by img_mount, NULL while none: img_slot_file())
} core_file_slot_t;

typedef struct {
	bool is_dir;
	char name[32];
	char dir[256];
	char filename[256];
} core_filebrowser_item_t;

typedef struct {
	uint8_t type;
	uint8_t def;
	char name[16+1];
	char hotkey[16+1];
	uint8_t keys[2];
	uint16_t opt_name[MAX_OSD_ITEM_OPTIONS]; // the option names: offsets in core.opt_names (core_osd_option())
	uint8_t options_len;
	uint8_t val;
	uint8_t prev_val;
	uint8_t slot_id;
	uint8_t flags; // CORE_OSD_FLAG_*
	uint8_t page;      // the page the item is on, 0: the main menu
	uint8_t open_page; // a page entry: the page it opens
	uint8_t cond_item; // the switch the item depends on + 1, 0: none
	uint8_t cond;      // CORE_OSD_COND_*
	uint8_t sw;        // the switch number of SYS SETVAL, 255: none
	uint8_t radio_item; // a radio row: its switch; the option is the distance from it - 1
	uint8_t opt_value[MAX_OSD_ITEM_OPTIONS]; // the byte sent for an option
	char key[16+1];    // kgo2: the key of the item (the user's settings)
} core_osd_t;

typedef struct {
	uint8_t val;
	uint8_t prev_val;
} core_eeprom_t;

// actions of the on-board buttons (the BUTTONS section, make_core "buttons")
enum btn_action_e {
	BTN_ACTION_CORE = 0,    // press / release go to the core (SYS BTN)
	BTN_ACTION_NONE,
	BTN_ACTION_OSD,         // toggle the osd
	BTN_ACTION_MENU,        // back to the boot core
	BTN_ACTION_RELOAD,      // load the core again
	BTN_ACTION_BOOTSEL,     // reboot the mcu into BOOTSEL
	BTN_ACTION_MSC,         // reboot into USB mass storage
	BTN_ACTION_MSC2,        // the same with the second SD card (the slot of the FPGA)
	BTN_ACTION_COUNT
};

#define CORE_BUTTONS 2 // btn3..btn6 of the header are the Mini G extra buttons (not used yet)

typedef struct {
	uint8_t press;     // btn_action_e
	uint8_t hold;      // btn_action_e, BTN_ACTION_NONE: no hold
	uint16_t hold_ms;
} core_btn_t;

typedef struct {
	char id[32+1];
	char build[8+1];
	char name[32+1];
	char filename[32+1];
	uint8_t order;
	bool visible;
	uint8_t type;
	uint32_t bitstream_length;
	uint8_t eeprom_bank;
	uint8_t rtc_type;
	uint8_t spi_freq;
	char drives[17+1];   // kgo2: the names of the physical floppy drives ("A,B"), "" DF0 / DF1 (kg_drive_label)
	core_osd_t osd[MAX_OSD_ITEMS];
	uint8_t osd_len;
	// the option names of all items, 0 terminated, from offset 1 on (offset 0 is ""): the largest
	// released core (p4096) has 531 bytes
	char opt_names[CORE_OPT_NAMES_SIZE];
	uint16_t opt_names_len;
	core_eeprom_t eeprom[MAX_EEPROM_ITEMS];
	bool osd_need_save;
	char dir[256];       // the start dir of the file loader
	char save_dir[256];  // backup RAM files (loader save_dir)
	char save_name[33];  // kgo2: their name (loader save_name), "" the name of the game
	char loader_file[256]; // kgo2: the default file of the loader (its full path), "" none
	bool loader_autoload;  // the last / default file is loaded at the start
	core_btn_t btn[CORE_BUTTONS];
//	char last_file[32+1];
	uint16_t last_file_id;
	char file_extensions[256];
} core_item_t;

// a name of the file browser page: longer than a row of the bitmap OSD (41 chars), so a cut one
// gets its ellipsis there
typedef struct {
	char name[64+1];
} file_list_item_t;

typedef struct {
	uint16_t file_id;
	char hash[SORT_HASH_LEN];
} file_list_sort_item_t;

typedef struct {
	bool debug_enabled;
	bool watchdog_enabled; // with debug_enabled: the hang watchdog (hang_diag)
	bool ft_enabled;
	uint8_t ft_video_mode;
	uint8_t ft_sound;
	bool ft_click;
	bool ft_time;
	bool ft_date;
	bool ft_char;
	bool ft_3d_buttons;
	uint8_t ft_mouse_speed; // 1..5
	bool autoload_enabled;
	bool dvi_only;
	uint8_t autoload_timeout;
	char autoload_core[32+1];
	uint32_t color_bg;
	uint32_t color_gradient;
	uint32_t color_button;
	uint32_t color_active;
	uint32_t color_text;
	uint32_t color_text_active;
	uint32_t color_copyright;
	bool matrix_enabled;        // [matrix] enabled: off = the LED matrix stays dark
	uint8_t matrix_brightness;  // [matrix] brightness: 0 = by the core, 1..16
	kg_mx_style_t matrix_style;  // [matrix] clock_* / meter_*: the clock effect and the audio meters
	int16_t tz;                 // [setup] tz: the UTC offset of the NTP sync, minutes
	uint8_t core_sort;          // [setup] core_sort: core_sort_e, the order of the core list
} setup_t;

// the order of the core list ([setup] core_sort = name | file | order)
enum core_sort_e { CORE_SORT_NAME = 0, CORE_SORT_FILE, CORE_SORT_ORDER, CORE_SORT_COUNT };

enum osd_state_e {
    state_main = 0,
	state_setup,
	state_about,
	state_core_browser,
	state_file_loader,
	state_pad_mapper,
	state_rtc,
	state_wifi,
	state_settings,
	state_ft_setup,
	state_msc
};
