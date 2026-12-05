#include "main.h"
#include "ide_hdd.h"
#include "file_name.h"
#include "diag/hang_diag.h"
#include "hdd.h"

// The port of third_party/mist_hdd (hdd_port.h) on target 09 HDD of link v2, and the hard file of
// the F item of slot IDE_HDD_SLOT. hdd.c runs a whole command in the link service of APP (as in the
// main loop of MiST); every packet takes the SPI bus lock alone, so the INPUT task gets its turns.

#define HDD_UNIT 0                 // the master of the primary channel; the second channel is off
#define HDD_WAIT_MS 2000           // the Amiga takes the data of a block, or gives the next one, by then
#define HDD_WAIT_SPIN_US 2000      // polled at once for this long, then every 1 ms
#define HDD_SYNC_IDLE_MS 500       // the file is synced once the writes stop for this long
#define HDD_HANG_STEP 0xd0         // hang_step() of a wait

IDXFile *sd_image = NULL;          // only HDD_UNIT is opened; with sector_buffer only while a file is
                                   // (hdd_mem_get(): 10 KB that no other core needs)
static bool hdd_readonly = false;  // the item is read-only: the file opens for reading
static FIL *hdd_dirty = NULL;      // written, not synced yet
static uint32_t hdd_last_write_ms = 0;

// ---- hdd_port.h: the FPGA side ----

static unsigned char mist_bits(uint8_t st) {
  return ((st & LINK_HDD_CMD_REQ) ? CMD_IDECMD : 0) | ((st & LINK_HDD_DAT_REQ) ? CMD_IDEDAT : 0);
}

unsigned char GetFPGAStatus(void) {
  return mist_bits(link_hdd_status());
}

unsigned char hdd_wait_fpga(void) {
  uint32_t start = ms_now();
  uint32_t spin = us_now();
  for (;;) {
    uint8_t st = link_hdd_status();
    if (!(st & LINK_HDD_ENABLED)) return HDD_FPGA_GONE; // another core, or its link restarted
    unsigned char bits = mist_bits(st);
    if (bits) return bits;
    if (ms_since(start) >= HDD_WAIT_MS) return 0;
    hang_step(HDD_HANG_STEP); // a long wait is not a hang of APP
    if (us_now() - spin >= HDD_WAIT_SPIN_US) ms_delay(1);
  }
}

void hdd_tf_read(unsigned char words[16]) { link_hdd_tf_read(words); }
void hdd_tf_write(unsigned char addr, const unsigned char *regs, unsigned char n) { link_hdd_tf_write(addr, regs, n); }
void hdd_status_write(unsigned char status) { link_hdd_status_write(status); }
void hdd_data_write(const unsigned char *buf, unsigned len) { link_hdd_data_write(buf, len); }
void hdd_data_read(unsigned char *buf, unsigned words) { link_hdd_data_read(buf, (uint16_t) words); }

void hdd_led(bool on) {
  if (on) matrix_drive_access(IDE_HDD_SLOT, 0, false);
}

void hdd_file_written(FIL *f) {
  hdd_dirty = f;
  hdd_last_write_ms = ms_now();
}

void hdd_log(const char *fmt, ...) {
  if (!hw_setup.debug_enabled) return;
  va_list ap;
  va_start(ap, fmt);
  debug_vprintf(fmt, ap);
  va_end(ap);
  d_println();
}

FRESULT IDXOpen(IDXFile *f, const char *name, BYTE mode) {
  if (!hdd_readonly && sd_open(&f->file, name, mode)) return FR_OK;
  // a read-only file or item: the drive reads; a write ends with an error
  if (sd_open(&f->file, name, FA_READ)) {
    d_printf("HDD: %s opens read only", name); d_println();
    return FR_OK;
  }
  return FR_NO_FILE;
}

// ---- the requests of the core ----

static void ide_hdd_service(void) {
  unsigned char c1 = GetFPGAStatus();
  if (c1 & CMD_IDECMD) {
    HandleHDD(c1, 0, 0); // the second channel is off (hdd1_ena of the core)
  } else if (c1 & CMD_IDEDAT) {
    // a block of a write nobody waits for (its command ended): take it and end the transfer, or INT
    // would stay up
    d_println("HDD: a data block without a command, dropped");
    uint8_t *b = sector_buffer ? sector_buffer : malloc(512);
    if (b) link_hdd_data_read(b, 256);
    if (b != sector_buffer) free(b);
    link_hdd_status_write(IDE_STATUS_END | IDE_STATUS_IRQ | IDE_STATUS_ERR);
  }
}

void ide_hdd_register(void) {
  link_hdd_on_request(ide_hdd_service);
}

// ---- the hard file of the slot ----

bool ide_hdd_slot(uint8_t slot) {
  return slot == IDE_HDD_SLOT && link_has(LINK_CAP_HDD);
}

static void hdd_sync(void) {
  if (hdd_dirty && sd_is_open(hdd_dirty)) f_sync(hdd_dirty);
  hdd_dirty = NULL;
}

// the file of unit 0 as last mounted ("" none), and whether the slot was mounted since the core
// started: an HDF change resets the Amiga, as on MiST, the mount at the start of the core does not
static char hdd_path[sizeof(((hardfileTYPE *) 0)->name)];
static bool hdd_mounted_before = false;

static void hdd_close_files(void) {
  hdd_sync();
  for (uint8_t i = 0; i < HARDFILES; i++) {
    if (sd_image) sd_close(&sd_image[i].file); // f_close syncs
    hardfile[i]->present = 0;
    hardfile[i]->enabled = HDF_DISABLED;
    hardfile[i]->name[0] = '\0';
  }
  free(sd_image);
  free(sector_buffer);
  sd_image = NULL;
  sector_buffer = NULL;
}

// the buffers of hdd.c while a hard file is open; false: no memory
static bool hdd_mem_get(void) {
  sd_image = calloc(HARDFILES, sizeof(IDXFile));
  sector_buffer = malloc(SECTOR_BUFFER_SIZE); // newlib: 8-aligned
  if (sd_image && sector_buffer) return true;
  free(sd_image);
  free(sector_buffer);
  sd_image = NULL;
  sector_buffer = NULL;
  return false;
}

void ide_hdd_close(void) {
  hdd_close_files();
  hdd_path[0] = '\0';
  hdd_mounted_before = false;
}

static void hdd_open(uint8_t slot) {
  core_file_slot_t *fs = &file_slots[slot];
  hdd_close_files();
  matrix_drive_mount(slot, 0);
  if (!fs->is_mounted) {
    d_println("HDD: no hard file");
    return;
  }
  if (!hdd_mem_get()) {
    d_println("HDD: no memory for the hard file");
    fs->is_mounted = false;
    return;
  }
  hardfileTYPE *hf = hardfile[HDD_UNIT];
  char dir[sizeof(fs->dir) + 1];
  snprintf(dir, sizeof(dir), "%s%s", fs->dir[0] == '/' ? "" : "/", fs->dir);
  kg_path_join(hf->name, sizeof(hf->name), dir, fs->filename);
  // the kind of the file, as the menu of MiST: an RDB (RDSK), or a file system without one (DOS,
  // PFS, SFS: the drive gets a fake RDB in front of it)
  unsigned char type = GetHDFFileType(hf->name);
  hf->enabled = type == HDF_FILETYPE_DOS ? (HDF_FILE | HDF_SYNTHRDB) : type == HDF_FILETYPE_NOTFOUND ? HDF_DISABLED : HDF_FILE;
  hdd_readonly = fs->readonly;
  if (!OpenHardfile(HDD_UNIT, true)) {
    d_printf("HDD: unable to open %s", hf->name); d_println();
    fs->is_mounted = false;
    hdd_close_files();
    return;
  }
  hdfTYPE *h = &hdf[HDD_UNIT];
  fs->wp = !(sd_image[HDD_UNIT].file.flag & FA_WRITE);
  uint32_t sectors = (uint32_t) (f_size(&sd_image[HDD_UNIT].file) / 512);
  d_printf("HDD: %s, %lu sectors, CHS %u/%u/%u, %s%s", hf->name, (unsigned long) sectors, h->cylinders, h->heads,
    h->sectors, type == HDF_FILETYPE_RDB ? "RDB" : type == HDF_FILETYPE_DOS ? "fake RDB" : "no RDB / file system",
    fs->wp ? ", read only" : ""); d_println();
  matrix_drive_mount(slot, sectors);
}

void ide_hdd_mount(uint8_t slot) {
  hdd_open(slot);
  const char *path = hardfile[HDD_UNIT]->name; // "" when nothing is open
  bool reset = kg_drive_changed(hdd_mounted_before, hdd_path, path);
  snprintf(hdd_path, sizeof(hdd_path), "%s", path);
  hdd_mounted_before = true;
  if (!reset) return;
  // the drive of the running Amiga changed: reset it (MiST: OsdReset after an HDF change), so
  // Kickstart finds the new drive and AmigaOS keeps no buffers of the old one
  int item = core_reset_item();
  d_printf("HDD: the hard file changed, %s", item >= 0 ? "reset" : "no Reset item in the core menu"); d_println();
  if (item >= 0) core_trigger((uint8_t) item);
}

void ide_hdd_tick(void) {
  if (hdd_dirty && ms_since(hdd_last_write_ms) >= HDD_SYNC_IDLE_MS) hdd_sync();
}
