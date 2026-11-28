#pragma once
// Unicard MZFREPO (Sharp MZ-800 / 700 / 1500, ports 50 command / status and 51 data), the firmware
// side of the sharpmz core (karabas-go-core-sharpmz docs/UNICARD.md, the behaviour in docs/MZFREPO.md).
// Hardware independent: the files go through uc_ops_t (FatFs in src/fpga/unicard_svc.c, POSIX in the
// host test). Behaves as the community Unicard3 firmware v0.26 (Manager V2.11b).
//
// The core prefetches: uc_xfer() answers one RPC call (XFER) with the status and up to 508 bytes of
// what port 51 would give next; the next call says how many of them the CPU really read (consumed),
// and the engine goes back to the state after exactly those reads (a snapshot and a replay).

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UC_NAME_MAX 255
#define UC_PATH_MAX 256

typedef struct {
  uint32_t size;
  uint16_t date, time;           // FAT format
  uint8_t attr;                  // 0x10 directory
  char name[UC_NAME_MAX + 1];    // UTF-8 long name
  char alt[13];                  // 8.3 alias, "" when the name is one
} uc_entry_t;

// results are FatFs FRESULT codes (0 ok); readdir: 0 an entry, -1 the end
typedef struct {
  int (*open)(const char *path, uint8_t fa_mode);
  int (*read)(uint8_t *buf, unsigned n, unsigned *got);
  int (*write)(const uint8_t *buf, unsigned n, unsigned *put);
  int (*seek)(uint32_t pos);
  uint32_t (*tell)(void);
  uint32_t (*size)(void);
  int (*trunc)(void);
  int (*sync)(void);
  void (*close)(void);
  int (*opendir)(const char *path);
  int (*readdir)(uc_entry_t *e);
  void (*closedir)(void);
  int (*stat)(const char *path, uc_entry_t *e);
  int (*unlink)(const char *path);
  int (*rename)(const char *from, const char *to);
  int (*mkdir)(const char *path);
  int (*utime)(const char *path, uint16_t date, uint16_t time);
  int (*getfree)(uint32_t *total, uint32_t *free);  // 512-byte sectors
  void (*rtc_get)(uint8_t t[6]);                    // day, month, year - 1980, hour, minute, second
  void (*rtc_set)(const uint8_t t[6], bool date);   // the date (t[0..2]) or the time (t[3..5])
  void (*mount)(uint8_t drive, const char *path);   // FDDMOUNT: "" = eject
  uint8_t (*pc_type)(void);                         // 0 MZ-800, 3 MZ-1500, 4 MZ-700
} uc_ops_t;

typedef struct {
  // the port machine
  uint8_t cmd, phase, err, ff_res, sts_pos, cnv;
  // parameters
  const char *fmt;               // the format of the command (B byte, S string)
  uint8_t fmt_i, pfree;
  uint16_t plen;
  uint8_t par[256];
  // output
  uint8_t out[UC_PATH_MAX + 8];
  uint16_t out_n, out_i;
  bool out_text;
  // the file
  bool file_open, eof;
  uint8_t file_mode;
  // the directory listing
  bool dir_open, dir_text, hoist, hoist_done;
  uint32_t dir_raw;              // raw entries read from the open directory
  char dir_path[UC_PATH_MAX];
  uc_entry_t hoisted;            // root: the first directory, listed first (Manager V2.11b)
  uint8_t ent[64];
  uint8_t ent_n, ent_i;
  char cwd[UC_PATH_MAX];
} uc_state_t;

typedef struct {
  const uc_ops_t *ops;
  uc_state_t s, snap;
  uint32_t snap_pos;             // the file position of the snapshot
} uc_t;

void uc_init(uc_t *u, const uc_ops_t *ops);
void uc_out(uc_t *u, uint8_t port, uint8_t v);      // port 0 = 50, 1 = 51
uint8_t uc_in(uc_t *u, uint8_t port);
uint8_t uc_status(const uc_t *u, int i);            // status byte i (0..3), as now
// one XFER: request (consumed, pairs), response (4 status bytes, data); returns the response length
uint16_t uc_xfer(uc_t *u, const uint8_t *req, uint16_t len, uint8_t *resp, uint16_t max);

uint8_t uc_ascii_to_sharp(uint8_t c);
uint8_t uc_sharp_to_ascii(uint8_t c);

#ifdef __cplusplus
}
#endif
