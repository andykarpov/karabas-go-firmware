// RPC service 4 UNICARD (docs/link_v2.md 5.9): the Unicard MZFREPO ports of the sharpmz core
// (karabas-go-core-sharpmz docs/UNICARD.md). The engine is lib/common/unicard.c; here are its files
// (FatFs on SD1, one file and one directory), the clock and FDDMOUNT (the image slots of the core).
// Served in APP, like every RPC request: the SD is used from APP only.
#include <stdio.h>
#include <string.h>
#include "ff.h"
#include "unicard.h"
#include "fpga/unicard_svc.h"
#include "fpga/core_loader.h"
#include "apps/app_core.h"
#include "storage/storage.h"
#include "rtc.h"
#include "types.h"

static FIL uc_fil;
static DIR uc_dir;
static uc_t uc;
static bool uc_ready;

static int o_open(const char *path, uint8_t mode) { return f_open(&uc_fil, path, mode); }
static int o_read(uint8_t *b, unsigned n, unsigned *got) { UINT g = 0; FRESULT r = f_read(&uc_fil, b, n, &g); *got = g; return r; }
static int o_write(const uint8_t *b, unsigned n, unsigned *put) { UINT p = 0; FRESULT r = f_write(&uc_fil, b, n, &p); *put = p; return r; }
static int o_seek(uint32_t pos) { return f_lseek(&uc_fil, pos); }
static uint32_t o_tell(void) { return (uint32_t) f_tell(&uc_fil); }
static uint32_t o_size(void) { return (uint32_t) f_size(&uc_fil); }
static int o_trunc(void) { return f_truncate(&uc_fil); }
static int o_sync(void) { return f_sync(&uc_fil); }
static void o_close(void) { f_close(&uc_fil); }
static int o_opendir(const char *path) { return f_opendir(&uc_dir, path); }
static void o_closedir(void) { f_closedir(&uc_dir); }

static void entry(const FILINFO *fi, uc_entry_t *e) {
  e->size = (fi->fattrib & AM_DIR) ? 0 : (uint32_t) fi->fsize;
  e->date = fi->fdate;
  e->time = fi->ftime;
  e->attr = fi->fattrib;
  snprintf(e->name, sizeof(e->name), "%s", fi->fname);
  snprintf(e->alt, sizeof(e->alt), "%s", fi->altname);
}

static int o_readdir(uc_entry_t *e) {
  static FILINFO fi;
  for (;;) {
    if (f_readdir(&uc_dir, &fi) != FR_OK || !fi.fname[0]) return -1;
    if (fi.fattrib & (AM_HID | AM_SYS)) continue;   // System Volume Information and the like
    entry(&fi, e);
    return 0;
  }
}

static int o_stat(const char *path, uc_entry_t *e) {
  static FILINFO fi;
  FRESULT r = f_stat(path, &fi);
  if (r == FR_OK) entry(&fi, e);
  return r;
}

static int o_unlink(const char *path) { return f_unlink(path); }
static int o_rename(const char *a, const char *b) { return f_rename(a, b); }
static int o_mkdir(const char *path) { return f_mkdir(path); }

// UTIME: FatFs here has no f_utime (FF_USE_CHMOD 0): the path is checked, the time kept
static int o_utime(const char *path, uint16_t date, uint16_t time) {
  static FILINFO fi;
  (void) date; (void) time;
  return f_stat(path, &fi);
}

static int o_getfree(uint32_t *total, uint32_t *free) {
  FATFS *fs;
  DWORD n;
  FRESULT r = f_getfree("", &n, &fs);
  if (r != FR_OK) return r;
  uint64_t t = (uint64_t)(fs->n_fatent - 2) * fs->csize, f = (uint64_t) n * fs->csize;
  *total = t > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t) t;
  *free = f > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t) f;
  return FR_OK;
}

static void o_rtc_get(uint8_t t[6]) {
  t[0] = rtc_get_day(); t[1] = rtc_get_month(); t[2] = (uint8_t)(rtc_get_year() + 20);
  t[3] = rtc_get_hour(); t[4] = rtc_get_minute(); t[5] = rtc_get_second();
}

static void o_rtc_set(const uint8_t t[6], bool date) {
  if (!rtc_has_clock()) return;
  if (date) {
    if (t[2] < 20 || t[2] > 119) return;
    rtc_set_day(t[0]); rtc_set_month(t[1]); rtc_set_year(t[2] - 20);
  } else {
    rtc_set_hour(t[3]); rtc_set_minute(t[4]); rtc_set_second(t[5]);
  }
  rtc_save();
}

// the OSD item of an image slot, -1 none
static int slot_item(uint8_t slot) {
  for (uint8_t i = 0; i < core.osd_len; i++)
    if (core.osd[i].type == CORE_OSD_TYPE_FILEMOUNTER && core.osd[i].slot_id == slot) return i;
  return -1;
}

// FDDMOUNT: drives 0 / 1 = Floppy A / B (slots 1 / 2), 5 = Quick Disk (slot 3); the mount is kept in
// /unicard/fdN.cfg (qd.cfg), which the Unicard Manager reads back
static void o_mount(uint8_t drive, const char *path) {
  static const uint8_t slots[8] = { 1, 2, 0, 0, 0, 3, 0, 0 };
  static const char *const cfg[8] = { "fd0", "fd1", "fd2", "fd3", "ramdisc", "qd", "emm", "sasi" };
  int pos = slots[drive] ? slot_item(slots[drive]) : -1;
  bool ok = false;
  if (pos >= 0) {
    if (path[0]) ok = app_core_mount_path((uint8_t) pos, path);
    else { app_core_eject_item((uint8_t) pos); ok = true; }
  }
  if (!ok) return;
  char name[32];
  snprintf(name, sizeof(name), "/unicard/%s.cfg", cfg[drive]);
  FIL f;
  if (f_open(&f, name, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
    UINT w;
    f_write(&f, path, (UINT) strlen(path), &w);
    if (path[0]) f_write(&f, "\n", 1, &w);
    f_close(&f);
  }
}

// REVD: the machine from the Model switch of the core (MZ-700 / MZ-800 / MZ-1500)
static uint8_t o_pc_type(void) {
  for (uint8_t i = 0; i < core.osd_len; i++) {
    if (strcmp(core.osd[i].name, "Model") != 0) continue;
    switch (core.osd[i].val) {
      case 0: return 4;
      case 2: return 3;
      default: return 0;
    }
  }
  return 0;
}

static const uc_ops_t ops = {
  o_open, o_read, o_write, o_seek, o_tell, o_size, o_trunc, o_sync, o_close,
  o_opendir, o_readdir, o_closedir, o_stat, o_unlink, o_rename, o_mkdir, o_utime, o_getfree,
  o_rtc_get, o_rtc_set, o_mount, o_pc_type
};

void unicard_svc_reset(void) {
  if (uc_ready) {
    if (uc.s.file_open) f_close(&uc_fil);
    if (uc.s.dir_open) f_closedir(&uc_dir);
  }
  uc_init(&uc, &ops);
  uc_ready = true;
}

uint16_t unicard_svc_xfer(const uint8_t *req, uint16_t len, uint8_t *out, uint16_t max) {
  if (!uc_ready) unicard_svc_reset();
  return uc_xfer(&uc, req, len, out, max);
}
