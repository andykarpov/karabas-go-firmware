// RPC service 5 UPDATE (docs/link_v2.md 5.9): the core updates of the boot menu (karabas-go-core-menu
// docs/PLAN.md Ф7). The menu downloads a .kg from the mirror of karabas.uk and checks its sha256; here
// it is written to /update/<file>.tmp and, on COMMIT, takes the place of /<file>, the old one moved
// into a backup folder of kgff's layout (backup_<date>/ + backup.json: kgff's Shift+BACKUP restores
// it). A core file is never left half written under its own name. Served in APP, like every RPC
// request: the SD is used from APP only.
//
// The firmware (lib/common/fw_slots.h): FW_BEGIN, WRITE as a core, FW_APPLY stages the image into
// slot B of the flash (storage/fw_flash), then the MCU starts again (the bootloader copies it).
#include <stdio.h>
#include <string.h>
#include "ff.h"
#include "kg_update.h"
#include "fw_slots.h"
#include "fpga/update_svc.h"
#include "storage/fw_flash.h"
#include "board/chip.h"
#include "hardware/watchdog.h"
#include "ms_time.h"
#include "storage/storage.h"
#include "config.h"
#include "main.h"
#include "types.h"

enum { ST_OK = 0, ST_UNKNOWN = 1, ST_ARGS = 2, ST_NOT_FOUND = 3, ST_IO = 4 };

#define UPDATE_DIR "/update"
#define MAX_BACKUP_CORES 96   // the .kg listed in backup.json (kgff restores the folder's .kg anyway)

static FIL uf;
static char file[33];        // the core being written, "" none
static uint32_t total;       // its size, from BEGIN
static bool is_fw;           // the file is a firmware image (FW_BEGIN)
static bool reboot;          // the MCU starts again (a staged firmware) 500 ms after reboot_from
static uint32_t reboot_from;
#define FW_FILE "firmware.kgfw"

static void tmp_path(char *p, size_t n) { snprintf(p, n, UPDATE_DIR "/%s.tmp", file); }

static void drop(void) {
  if (!file[0]) return;
  char tmp[48];
  tmp_path(tmp, sizeof(tmp));
  sd_close(&uf);
  f_unlink(tmp);
  file[0] = 0;
  is_fw = false;
}

void update_svc_reset(void) { drop(); }

static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t) p[3] << 24; }

static uint8_t open_tmp(const char *name, uint32_t size) {
  if (!has_sd) return ST_IO;
  sd1_info_t i;
  sd1_info(&i);
  if (i.free_kb != 0xFFFFFFFFu && i.free_kb < size / 1024 + 1024) return ST_IO; // the size + 1 MB
  FRESULT r = f_mkdir(UPDATE_DIR);
  if (r != FR_OK && r != FR_EXIST) return ST_IO;
  snprintf(file, sizeof(file), "%s", name);
  char tmp[48];
  tmp_path(tmp, sizeof(tmp));
  // FA_READ: FW_APPLY reads the image back
  if (!sd_open(&uf, tmp, FA_READ | FA_WRITE | FA_CREATE_ALWAYS)) { file[0] = 0; return ST_IO; }
  total = size;
  d_printf("UPDATE: %s, %lu bytes", file, (unsigned long) size); d_println();
  return ST_OK;
}

// BEGIN size (4), file name
static uint8_t u_begin(const uint8_t *d, uint16_t len) {
  if (len < 6 || d[len - 1] != 0 || memchr(d + 4, 0, len - 4) != d + len - 1) return ST_ARGS;
  const char *name = (const char *) d + 4;
  uint32_t size = u32(d);
  if (!kg_update_core_name_ok(name) || size == 0) return ST_ARGS;
  drop();
  return open_tmp(name, size);
}

// FW_BEGIN size (4): a firmware image (fw_slots.h), written by WRITE as a core
static uint8_t u_fw_begin(const uint8_t *d, uint16_t len) {
  if (len != 4) return ST_ARGS;
  uint32_t size = u32(d);
  if (size <= FW_HDR_SIZE || size > FW_SLOT_SIZE) return ST_ARGS;
  drop();
  if (!fw_flash_slots()) return ST_NOT_FOUND;
  uint8_t st = open_tmp(FW_FILE, size);
  if (st == ST_OK) is_fw = true;
  return st;
}

// FW_APPLY: the image written whole staged into slot B; the MCU starts again after the response
static uint8_t u_fw_apply(void) {
  if (!file[0] || !is_fw) return ST_NOT_FOUND;
  if ((uint32_t) f_size(&uf) != total) return ST_ARGS;
  uint8_t st = fw_flash_stage(&uf);
  drop();
  if (st == FW_ST_UNFIT) return ST_ARGS;     // refused before the flash: the firmware goes on
  if (st == FW_ST_IO) return ST_IO;
  // staged, or failed while writing: the board starts again after the response (its ~500 ms
  // through update_svc_tick, the hardware watchdog in case the loop does not get there)
  reboot = true;
  reboot_from = ms_now();
  watchdog_enable(3000, true);
  return st == FW_ST_OK ? ST_OK : ST_IO;
}

void update_svc_tick(void) {
  if (reboot && ms_since(reboot_from) >= 500) {
    d_printf("UPDATE: the new firmware starts"); d_println();
    chip_reboot();
  }
}

// WRITE offset (4), data -> the bytes written so far (4). An offset below them writes again (a
// block sent again after a lost response).
static uint8_t u_write(const uint8_t *d, uint16_t len, uint8_t *out, uint16_t *n) {
  if (!file[0]) return ST_NOT_FOUND;
  if (len < 5) return ST_ARGS;
  uint32_t ofs = u32(d), size = len - 4;
  uint32_t have = (uint32_t) f_size(&uf);
  if (ofs > have || ofs + size > total) return ST_ARGS;
  UINT put = 0;
  if ((f_tell(&uf) != ofs && f_lseek(&uf, ofs) != FR_OK) || f_write(&uf, d + 4, size, &put) != FR_OK || put != size) {
    drop();
    return ST_IO;
  }
  have = (uint32_t) f_size(&uf);
  memcpy(out, &have, 4);
  *n = 4;
  return ST_OK;
}

// backup.json of the folder: the .kg in it (its 7 KB only while it is written)
static void write_manifest(const char *folder) {
  struct {
    char json[4096];
    char names[MAX_BACKUP_CORES][33];
    const char *list[MAX_BACKUP_CORES];
    FIL f;
  } *m = malloc(sizeof(*m));
  if (!m) return;
  int count = 0;
  char path[64];
  snprintf(path, sizeof(path), "/%s", folder);
  DIR dir;
  FILINFO fi;
  if (f_opendir(&dir, path) != FR_OK) { free(m); return; }
  while (count < MAX_BACKUP_CORES && f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
    if (!(fi.fattrib & AM_DIR) && kg_update_core_name_ok(fi.fname)) {
      snprintf(m->names[count], sizeof(m->names[count]), "%s", fi.fname);
      m->list[count] = m->names[count];
      count++;
    }
  }
  f_closedir(&dir);
  int len = kg_update_backup_json(m->json, sizeof(m->json), folder, STRINGIZE_VALUE_OF(BUILD_VER), HW_ID, m->list, count);
  snprintf(path, sizeof(path), "/%s/backup.json", folder);
  UINT put;
  if (len >= 0 && f_open(&m->f, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
    f_write(&m->f, m->json, (UINT) len, &put);
    f_close(&m->f);
  }
  free(m);
}

// COMMIT backup folder: the old /<file> out of the way, the .tmp as /<file>, then backup.json. The
// old file goes into /<folder>/, or, when an earlier commit of this run saved it there already (that
// one is the file as it was before the run), to /update/<file>.old, deleted after the swap. Between
// the two renames (metadata only) the card has no /<file>; a failed second one puts the old back.
static uint8_t u_commit(const uint8_t *d, uint16_t len) {
  if (!file[0]) return ST_NOT_FOUND;
  if (is_fw || len < 2 || d[len - 1] != 0) return ST_ARGS;
  const char *folder = (const char *) d;
  if (strlen(folder) != (size_t) len - 1 || !kg_update_backup_name_ok(folder)) return ST_ARGS;
  if ((uint32_t) f_size(&uf) != total) return ST_ARGS;
  if (f_close(&uf) != FR_OK) { drop(); return ST_IO; }
  char tmp[48], core_path[40], saved[80];
  tmp_path(tmp, sizeof(tmp));
  snprintf(core_path, sizeof(core_path), "/%s", file);
  const char *old = 0;      // where the old file went, 0: there was none
  FILINFO fi;
  if (f_stat(core_path, &fi) == FR_OK) {
    char dir[40];
    snprintf(dir, sizeof(dir), "/%s", folder);
    FRESULT r = f_mkdir(dir);
    if (r != FR_OK && r != FR_EXIST) { drop(); return ST_IO; }
    snprintf(saved, sizeof(saved), "/%s/%s", folder, file);
    if (f_stat(saved, &fi) == FR_OK) {   // saved before in this run
      snprintf(saved, sizeof(saved), UPDATE_DIR "/%s.old", file);
      f_unlink(saved);
    }
    if (f_rename(core_path, saved) != FR_OK) { drop(); return ST_IO; }
    old = saved;
  }
  if (f_rename(tmp, core_path) != FR_OK) {
    if (old) f_rename(old, core_path);
    drop();
    return ST_IO;
  }
  bool backed_up = old && strncmp(old, UPDATE_DIR "/", sizeof(UPDATE_DIR)) != 0;
  if (old && !backed_up) f_unlink(old);
  if (backed_up) write_manifest(folder);
  d_printf("UPDATE: %s installed%s", file, backed_up ? ", the old one in the backup" : ""); d_println();
  file[0] = 0;
  return ST_OK;
}

uint8_t update_svc(uint8_t fn, const uint8_t *data, uint16_t len, uint8_t *out, uint16_t *n) {
  switch (fn) {
    case 0: return u_begin(data, len);
    case 1: return u_write(data, len, out, n);
    case 2: return u_commit(data, len);
    case 3: drop(); return ST_OK; // ABORT
    case 4: return u_fw_begin(data, len);
    case 5: return u_fw_apply();
    default: return ST_UNKNOWN;
  }
}
