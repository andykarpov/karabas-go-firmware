// third_party/mist_hdd (hdd.c of mist-firmware, GPL-3) on the host: the geometry, the fake RDB,
// CHS / LBA, and the ATA commands against a model of the core (ide.v of Minimig behind target 09 HDD
// of link v2) and of the Amiga that reads and writes its fifo. The packet order of the commands of
// karabas-go-core-nanomig-aga src/sim/tb_hdd_mist.v (its model of hdd.c, checked against the RTL)
// is checked here against hdd.c itself.
#include <unity.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

// upstream code: unused parameters of its handlers (the firmware builds it with -Wall, not -Wextra)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../../third_party/mist_hdd/hdd.c"
#pragma GCC diagnostic pop

// ---------------- files (ff.h) ----------------

#define MAX_FILES 2
static struct {
  const char *name;
  uint8_t *data;
  FSIZE_t size;
  bool ro;
} files[MAX_FILES];
static int file_grew, file_syncs, file_written;
static long fail_sector = -1; // f_read of this sector of the file fails (an SD card error)

static void add_file(int i, const char *name, uint8_t *data, FSIZE_t size, bool ro) {
  files[i].name = name;
  files[i].data = data;
  files[i].size = size;
  files[i].ro = ro;
}

FRESULT f_open(FIL *fp, const char *path, BYTE mode) {
  for (int i = 0; i < MAX_FILES; i++) {
    if (files[i].name && strcmp(files[i].name, path) == 0) {
      if ((mode & FA_WRITE) && files[i].ro) return FR_DENIED;
      fp->data = files[i].data;
      fp->size = files[i].size;
      fp->fptr = 0;
      fp->flag = mode;
      return FR_OK;
    }
  }
  return FR_NO_FILE;
}

FRESULT f_close(FIL *fp) {
  fp->data = NULL;
  return FR_OK;
}

FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br) {
  *br = 0;
  if (!fp->data) return FR_INVALID_OBJECT;
  FSIZE_t n = fp->fptr < fp->size ? fp->size - fp->fptr : 0;
  if (n > btr) n = btr;
  if (fail_sector >= 0 && (FSIZE_t) fail_sector * 512 < fp->fptr + n && (FSIZE_t) (fail_sector + 1) * 512 > fp->fptr)
    return FR_DISK_ERR;
  memcpy(buff, fp->data + fp->fptr, (size_t) n);
  fp->fptr += n;
  *br = (UINT) n;
  return FR_OK;
}

FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw) {
  *bw = 0;
  if (!fp->data) return FR_INVALID_OBJECT;
  if (!(fp->flag & FA_WRITE)) return FR_DENIED;
  if (fp->fptr + btw > fp->size) { file_grew++; return FR_DISK_ERR; }
  memcpy(fp->data + fp->fptr, buff, btw);
  fp->fptr += btw;
  *bw = btw;
  return FR_OK;
}

FRESULT f_lseek(FIL *fp, FSIZE_t ofs) {
  if (!fp->data) return FR_INVALID_OBJECT;
  if (ofs > fp->size) {
    if (fp->flag & FA_WRITE) file_grew++; // FatFs grows a file open for writing
    ofs = fp->size;
  }
  fp->fptr = ofs;
  return FR_OK;
}

FRESULT f_sync(FIL *fp) {
  (void) fp;
  file_syncs++;
  return FR_OK;
}

// ---------------- hdd_port.h: the core and the Amiga ----------------

// the port sets these while a hard file is open (src/storage/ide_hdd.c); here always
static IDXFile images[HARDFILES];
IDXFile *sd_image = images;
static unsigned char sector_mem[SECTOR_BUFFER_SIZE] __attribute__ ((aligned(4)));

FRESULT IDXOpen(IDXFile *f, const char *name, BYTE mode) {
  if (f_open(&f->file, name, mode) == FR_OK) return FR_OK;
  return f_open(&f->file, name, FA_READ);
}

#define FIFO_WORDS 4096
static struct {
  uint8_t tf[8];          // the task file (7 = the command)
  bool busy, pio_in, pio_out, err;
  bool drq;               // as last computed by core_bits()
  uint16_t fifo[FIFO_WORDS];
  unsigned fifo_in, fifo_out;
  uint8_t last_status;
  bool amiga_gone;        // the Amiga takes no data (it was reset)
  bool core_gone;         // the target answers no more (another core)
  bool new_command;       // the Amiga writes a new command instead of the data
  bool reset_after_block; // the Amiga is reset after the first block of a read, then writes a command
  uint8_t *rx;            // what the Amiga read
  unsigned rx_bytes;
  const uint8_t *tx;      // what the Amiga writes, block by block
  unsigned tx_sectors, tx_block;
  unsigned count;         // the sector counter of ide.v (the sectors the Amiga has still to move)
  unsigned polls;
  char ops[4096];         // the packets, in order
} m;
static uint8_t amiga_rx[300 * 512];

static void op(const char *fmt, ...) {
  char s[32];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(s, sizeof(s), fmt, ap);
  va_end(ap);
  if (m.ops[0]) strncat(m.ops, ";", sizeof(m.ops) - strlen(m.ops) - 1);
  strncat(m.ops, s, sizeof(m.ops) - strlen(m.ops) - 1);
}

static unsigned fifo_avail(void) { return m.fifo_in - m.fifo_out; }

// the Amiga reads all the fifo of a pio in command, or writes a block when the fifo of a pio out one is
// empty; then the request bits of ide.v (cmd = BSY = busy & !DRQ, dat = a sector in the fifo)
static unsigned char core_bits(void) {
  if (m.core_gone) return 0;
  if (!m.amiga_gone && m.pio_in && fifo_avail() > 0) {
    while (fifo_avail() > 0) {
      uint16_t w = m.fifo[m.fifo_out++];
      m.rx[m.rx_bytes++] = w >> 8;
      m.rx[m.rx_bytes++] = w & 0xFF;
      if (m.rx_bytes % 512 == 0 && m.count) m.count--;
    }
    m.fifo_in = m.fifo_out = 0;
  }
  if (m.reset_after_block && m.pio_in && m.rx_bytes >= 512) {
    // the Amiga took a block, then a reset and the first command of Kickstart: a new task file, BSY
    m.reset_after_block = false;
    m.pio_in = m.pio_out = false;
    m.fifo_in = m.fifo_out = 0;
    memset(m.tf, 0, sizeof(m.tf));
    m.tf[6] = 0xA0;
    m.tf[7] = ACMD_IDENTIFY_DEVICE;
    m.busy = true;
  }
  if (m.new_command && m.pio_out) {
    m.new_command = false;
    m.pio_out = false;
    m.busy = true; // a command written: the fifo is reset, BSY
    m.fifo_in = m.fifo_out = 0;
  }
  if (!m.amiga_gone && m.pio_out && fifo_avail() == 0 && m.tx_sectors > 0) {
    unsigned n = m.tx_sectors < m.tx_block ? m.tx_sectors : m.tx_block;
    for (unsigned i = 0; i < n * 256; i++) {
      m.fifo[m.fifo_in++] = (m.tx[0] << 8) | m.tx[1];
      m.tx += 2;
    }
    m.tx_sectors -= n;
    m.count -= n;
  }
  bool drq = (m.pio_in && fifo_avail() > 0) || (m.pio_out && fifo_avail() < 256 && m.count > 0);
  m.drq = drq;
  return ((m.busy && !drq) ? CMD_IDECMD : 0) | ((m.pio_out && fifo_avail() >= 256) ? CMD_IDEDAT : 0);
}

unsigned char GetFPGAStatus(void) { return core_bits(); }

unsigned char hdd_wait_fpga(void) {
  for (int i = 0; i < 100; i++) {
    m.polls++;
    if (m.core_gone) return HDD_FPGA_GONE;
    unsigned char bits = core_bits();
    if (bits) return bits;
  }
  return 0; // the timeout
}

void hdd_tf_read(unsigned char words[16]) {
  op("TR");
  for (int i = 0; i < 8; i++) {
    words[2 * i] = 0;
    words[2 * i + 1] = m.tf[i];
  }
}

void hdd_tf_write(unsigned char addr, const unsigned char *regs, unsigned char n) {
  op("TF%02x", regs[0]);
  TEST_ASSERT_EQUAL_UINT8(1, addr);
  TEST_ASSERT_EQUAL_UINT8(6, n);
  if (!m.busy || m.drq) return; // ide.v takes the writes of the firmware only while BSY (busy & !DRQ)
  for (unsigned i = 0; i < n; i++) m.tf[addr + i] = regs[i];
}

void hdd_status_write(unsigned char st) {
  op("ST%02x", st);
  m.last_status = st;
  if (st & IDE_STATUS_ERR) m.err = m.busy;
  if (st & IDE_STATUS_END) {
    m.busy = m.pio_out = false; // pio in stays while the data of the last block are in the fifo (DRQ)
  } else {
    if (st & IDE_STATUS_RDY) { m.pio_in = true; m.pio_out = false; }
    if (st & IDE_STATUS_REQ) m.pio_out = true;
  }
}

void hdd_data_write(const unsigned char *buf, unsigned len) {
  op("DW%u", len);
  TEST_ASSERT_TRUE(len % 2 == 0);
  TEST_ASSERT_TRUE(fifo_avail() + len / 2 <= FIFO_WORDS);
  for (unsigned i = 0; i < len; i += 2) m.fifo[m.fifo_in++] = (buf[i] << 8) | buf[i + 1];
}

void hdd_data_read(unsigned char *buf, unsigned words) {
  op("DR%u", words);
  TEST_ASSERT_TRUE(fifo_avail() >= words);
  for (unsigned i = 0; i < words; i++) {
    uint16_t w = m.fifo[m.fifo_out++];
    buf[2 * i] = w >> 8;
    buf[2 * i + 1] = w & 0xFF;
  }
  if (fifo_avail() == 0) m.fifo_in = m.fifo_out = 0;
}

void hdd_led(bool on) { (void) on; }
void hdd_file_written(FIL *f) { (void) f; file_written++; }
void hdd_log(const char *fmt, ...) { (void) fmt; }

// ---------------- helpers ----------------

#define IMG_SECTORS 600
static uint8_t img[IMG_SECTORS * 512];

static uint8_t pattern(uint32_t sector, unsigned byte) {
  return (uint8_t) (sector * 7 + byte * 13 + (byte >> 8) + (sector >> 8) * 3);
}

static void fill_image(uint8_t *data, uint32_t sectors) {
  for (uint32_t s = 0; s < sectors; s++)
    for (unsigned b = 0; b < 512; b++) data[s * 512 + b] = pattern(s, b);
}

static uint32_t be32(const uint8_t *p) {
  return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3];
}

// unit 0 with the file as the firmware mounts it (ide_hdd_mount)
static void mount(uint8_t *data, uint32_t sectors, bool ro) {
  add_file(0, "/amiga/test.hdf", data, (FSIZE_t) sectors * 512, ro);
  strcpy(hardfile[0]->name, "/amiga/test.hdf");
  unsigned char type = GetHDFFileType(hardfile[0]->name);
  hardfile[0]->enabled = type == HDF_FILETYPE_DOS ? (HDF_FILE | HDF_SYNTHRDB) : type == HDF_FILETYPE_NOTFOUND ? HDF_DISABLED : HDF_FILE;
  TEST_ASSERT_EQUAL_UINT8(1, OpenHardfile(0, true));
}

// a command of the Amiga: the task file (LBA mode, or CHS with lba = cylinder << 8 | sector and the
// head in dev), BSY, then the firmware as on IRQ bit 9
static void issue(uint8_t cmd, uint8_t count, uint32_t lba, uint8_t dev) {
  memset(m.tf, 0, sizeof(m.tf));
  m.tf[2] = count;
  m.tf[3] = lba & 0xFF;
  m.tf[4] = (lba >> 8) & 0xFF;
  m.tf[5] = (lba >> 16) & 0xFF;
  m.tf[6] = dev | ((lba >> 24) & 0x0F);
  m.tf[7] = cmd;
  m.busy = true;
  m.count = count ? count : 256;
  m.err = m.pio_in = m.pio_out = false;
  m.fifo_in = m.fifo_out = 0;
  m.ops[0] = 0;
  m.rx = amiga_rx;
  m.rx_bytes = 0;
  unsigned char c1 = GetFPGAStatus();
  TEST_ASSERT_EQUAL_HEX8(CMD_IDECMD, c1);
  HandleHDD(c1, 0, 0);
  core_bits(); // the Amiga reads the last block
}
#define LBA 0xE0 // DEV 0, LBA

static uint32_t tf_lba(void) {
  return m.tf[3] | (m.tf[4] << 8) | (m.tf[5] << 16) | ((uint32_t) (m.tf[6] & 0x0F) << 24);
}

void setUp() {
  sector_buffer = sector_mem;
  memset(&m, 0, sizeof(m));
  memset(files, 0, sizeof(files));
  for (int i = 0; i < HARDFILES; i++) {
    f_close(&sd_image[i].file);
    memset(hardfile[i], 0, sizeof(*hardfile[i]));
  }
  memset(hdf, 0, sizeof(hdf));
  file_grew = file_syncs = file_written = 0;
  fail_sector = -1;
  fill_image(img, IMG_SECTORS);
}
void tearDown() {}

// ---------------- tests ----------------

// the blocks are 128 longs whatever the size of long (64 bits here)
static void test_struct_sizes() {
  TEST_ASSERT_EQUAL(256, sizeof(struct RigidDiskBlock));
  TEST_ASSERT_EQUAL(256, sizeof(struct PartitionBlock));
  TEST_ASSERT_EQUAL(0, (uintptr_t) sector_buffer % 4);
}

static void test_chs2lba() {
  hdf[0].heads = 16;
  hdf[0].sectors = 63;
  TEST_ASSERT_EQUAL_UINT32(0, chs2lba(0, 0, 1, 0, 0));
  TEST_ASSERT_EQUAL_UINT32((1 * 16 + 2) * 63 + 3 - 1, chs2lba(1, 2, 3, 0, 0));
  TEST_ASSERT_EQUAL_UINT32(65535u * 16 * 63 + 15 * 63 + 62, chs2lba(65535, 15, 63, 0, 0));
  // LBA mode: LBA 27..24 in the head, 23..8 in the cylinder, 7..0 in the sector number
  TEST_ASSERT_EQUAL_UINT32(0x0ABCDEF1, chs2lba(0xBCDE, 0x0A, 0xF1, 0, 0x40));
}

// WinUAE compatible geometry (from the file size)
static void geometry(uint32_t sectors, int type, unsigned c, unsigned h, unsigned s) {
  static uint8_t one[512];
  add_file(1, "/g.hdf", one, (FSIZE_t) sectors * 512, false); // the size only
  hdfTYPE g;
  memset(&g, 0, sizeof(g));
  g.type = type;
  g.idxfile = &sd_image[3];
  TEST_ASSERT_EQUAL(FR_OK, f_open(&g.idxfile->file, "/g.hdf", FA_READ));
  GetHardfileGeometry(&g, true);
  TEST_ASSERT_EQUAL_UINT16(c, g.cylinders);
  TEST_ASSERT_EQUAL_UINT16(h, g.heads);
  TEST_ASSERT_EQUAL_UINT16(s, g.sectors);
}

static void test_geometry() {
  geometry(204800, HDF_FILE, 812, 4, 63);                     // 100 MB
  geometry(16777216, HDF_FILE, 53261, 5, 63);                 // 8 GB
  geometry(4194304, HDF_FILE, 16644, 4, 63);                  // 2 GB: over 16383 cylinders at 4 heads, under 65535
  geometry(64000, HDF_FILE | HDF_SYNTHRDB, 2001, 1, 32);      // a WinUAE file: 32 sectors, a cylinder for the RDB
  geometry(32 * 4 * 1000 + 5, HDF_FILE | HDF_SYNTHRDB, 4001, 1, 32); // no exact fit: 1 head
}

// a file without an RDB: the RDB and the partition of hdd.c in front of it
static void test_fake_rdb() {
  memcpy(img, "DOS\1", 4);
  mount(img, IMG_SECTORS, false);
  TEST_ASSERT_EQUAL(HDF_FILE | HDF_SYNTHRDB, hdf[0].type);
  TEST_ASSERT_EQUAL(-(int32_t) (hdf[0].heads * hdf[0].sectors), hdf[0].offset);

  FakeRDB(0, 0);
  TEST_ASSERT_EQUAL_MEMORY("RDSK", sector_buffer, 4);
  uint32_t sum = 0;
  for (int i = 0; i < 0x40; i++) sum += be32(sector_buffer + 4 * i);
  TEST_ASSERT_EQUAL_UINT32(0, sum);
  TEST_ASSERT_EQUAL_UINT32(hdf[0].cylinders, be32(sector_buffer + 64));  // rdb_Cylinders
  TEST_ASSERT_EQUAL_UINT32(hdf[0].sectors, be32(sector_buffer + 68));    // rdb_Sectors
  TEST_ASSERT_EQUAL_UINT32(hdf[0].heads, be32(sector_buffer + 72));      // rdb_Heads
  TEST_ASSERT_EQUAL_MEMORY("Do not ", sector_buffer + 160, 7);           // rdb_DiskVendor

  FakeRDB(0, 1);
  TEST_ASSERT_EQUAL_MEMORY("PART", sector_buffer, 4);
  sum = 0;
  for (int i = 0; i < 0x40; i++) sum += be32(sector_buffer + 4 * i);
  TEST_ASSERT_EQUAL_UINT32(0, sum);
  TEST_ASSERT_EQUAL_MEMORY("\003DH0", sector_buffer + 36, 4);            // pb_DriveName
  TEST_ASSERT_EQUAL_UINT32(0x444f5301, be32(sector_buffer + 128 + 64));  // de_DosType

  // READ of LBA 0..2 + the cylinder: RDSK, PART, a zero block, then the file from its block 0
  uint32_t cyl = hdf[0].heads * hdf[0].sectors;
  issue(ACMD_READ_SECTORS, 3, 0, LBA);
  TEST_ASSERT_EQUAL_UINT(3 * 512, m.rx_bytes);
  TEST_ASSERT_EQUAL_MEMORY("RDSK", amiga_rx, 4);
  TEST_ASSERT_EQUAL_MEMORY("PART", amiga_rx + 512, 4);
  for (int i = 0; i < 512; i++) TEST_ASSERT_EQUAL_UINT8(0, amiga_rx[1024 + i]);
  issue(ACMD_READ_SECTORS, 2, cyl - 1, LBA);
  TEST_ASSERT_EQUAL_UINT(2 * 512, m.rx_bytes);
  TEST_ASSERT_EQUAL_MEMORY(img, amiga_rx + 512, 512);
}

static void test_hdf_types() {
  memcpy(img, "RDSK", 4);
  add_file(0, "/a.hdf", img, IMG_SECTORS * 512, false);
  TEST_ASSERT_EQUAL(HDF_FILETYPE_RDB, GetHDFFileType("/a.hdf"));
  memcpy(img, "PFS\3", 4);
  TEST_ASSERT_EQUAL(HDF_FILETYPE_DOS, GetHDFFileType("/a.hdf"));
  memcpy(img + 3 * 512, "RDSK", 4); // an RDB may be in any of the first 16 blocks
  memcpy(img, "xxxx", 4);
  TEST_ASSERT_EQUAL(HDF_FILETYPE_RDB, GetHDFFileType("/a.hdf"));
  memset(img, 0, 16 * 512);
  TEST_ASSERT_EQUAL(HDF_FILETYPE_UNKNOWN, GetHDFFileType("/a.hdf"));
  TEST_ASSERT_EQUAL(HDF_FILETYPE_NOTFOUND, GetHDFFileType("/none.hdf"));
}

// the order of tb_hdd_mist.v (karabas-go-core-nanomig-aga, the model of hdd.c checked against ide.v)
static void test_identify() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_IDENTIFY_DEVICE, 0, 0, 0xA0);
  TEST_ASSERT_EQUAL_STRING("TR;TF00;ST08;DW512;ST90", m.ops);
  TEST_ASSERT_EQUAL_UINT(512, m.rx_bytes);
  // the words go low byte first (ATA_IdentifyDevice of MiST)
  #define ID(i) (amiga_rx[2 * (i)] | (amiga_rx[2 * (i) + 1] << 8))
  TEST_ASSERT_EQUAL_HEX16(0x0040, ID(0));
  TEST_ASSERT_EQUAL_UINT16(hdf[0].cylinders, ID(1));
  TEST_ASSERT_EQUAL_UINT16(hdf[0].heads, ID(3));
  TEST_ASSERT_EQUAL_UINT16(hdf[0].sectors, ID(6));
  TEST_ASSERT_EQUAL_HEX16(0x8010, ID(47)); // 16 sectors per READ / WRITE MULTIPLE block
  TEST_ASSERT_EQUAL_HEX16(0x0200, ID(49)); // LBA
  uint32_t total = (uint32_t) hdf[0].cylinders * hdf[0].heads * hdf[0].sectors;
  TEST_ASSERT_EQUAL_UINT32(total, ID(60) | ((uint32_t) ID(61) << 16));
  // the model: the file name (byte swapped words, as the ATA strings)
  TEST_ASSERT_EQUAL_MEMORY("AYUQEB", amiga_rx + 54, 6);
  TEST_ASSERT_EQUAL_MEMORY("ettsh.fd", amiga_rx + 54 + 8, 8);
  TEST_ASSERT_EQUAL_HEX8(IDE_STATUS_END | IDE_STATUS_IRQ, m.last_status);
}

static void test_read_sectors() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_READ_SECTORS, 2, 1, LBA);
  // tb_hdd_mist.v with one TR more before each block after the first (SameCommand of the port: the
  // task file is still the one of this READ)
  TEST_ASSERT_EQUAL_STRING("TR;ST08;TF00;ST10;DW512;ST08;TR;TF00;ST10;DW512;ST80", m.ops);
  TEST_ASSERT_EQUAL_UINT(1024, m.rx_bytes);
  TEST_ASSERT_EQUAL_MEMORY(img + 512, amiga_rx, 1024);
  TEST_ASSERT_EQUAL_UINT32(3, tf_lba()); // the address after the last sector
  TEST_ASSERT_FALSE(m.err);
}

// a count of 0 is 256 sectors; blocks of 16 (SET MULTIPLE MODE)
static void test_read_multiple_256() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_SET_MULTIPLE_MODE, 16, 0, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST90", m.ops);
  issue(ACMD_READ_MULTIPLE, 0, 10, LBA);
  TEST_ASSERT_EQUAL_UINT(256 * 512, m.rx_bytes);
  TEST_ASSERT_EQUAL_MEMORY(img + 10 * 512, amiga_rx, 256 * 512);
  TEST_ASSERT_EQUAL_UINT32(266, tf_lba());
  // 16 blocks: each a status, its task file, 16 sectors in 16 packets
  int blocks = 0, packets = 0;
  for (const char *p = m.ops; (p = strstr(p, "ST10")); p++) blocks++;
  for (const char *p = m.ops; (p = strstr(p, "DW8192")); p++) packets++;
  TEST_ASSERT_EQUAL(16, blocks);
  TEST_ASSERT_EQUAL(16, packets); // a block per call (link_hdd_data_write sends it a sector per packet)
  TEST_ASSERT_EQUAL_HEX8(IDE_STATUS_END, m.last_status);
}

static void test_write_multiple() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_SET_MULTIPLE_MODE, 8, 0, LBA);
  static uint8_t data[20 * 512];
  for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t) (i * 31 + 5);
  m.tx = data;
  m.tx_sectors = 20;
  m.tx_block = 8;
  issue(ACMD_WRITE_MULTIPLE, 20, 50, LBA);
  TEST_ASSERT_EQUAL_MEMORY(data, img + 50 * 512, sizeof(data));
  TEST_ASSERT_EQUAL_UINT8(pattern(49, 511), img[50 * 512 - 1]);
  TEST_ASSERT_EQUAL_UINT8(pattern(70, 0), img[70 * 512]);
  // blocks of 8, 8, 4: the interrupt after each, the end with the last
  TEST_ASSERT_NOT_NULL(strstr(m.ops, "ST10;"));
  TEST_ASSERT_EQUAL_HEX8(IDE_STATUS_END | IDE_STATUS_IRQ, m.last_status);
  int irqs = 0;
  for (const char *p = m.ops; (p = strstr(p, "ST10")); p++) irqs++;
  TEST_ASSERT_EQUAL(2, irqs);
  TEST_ASSERT_EQUAL_UINT32(70, tf_lba());
  TEST_ASSERT_EQUAL(0, file_grew);
  TEST_ASSERT_EQUAL(0, file_syncs);   // no sync per block: the firmware syncs when the writes stop
  TEST_ASSERT_EQUAL(3, file_written);
}

static void test_write_sectors() {
  mount(img, IMG_SECTORS, false);
  static uint8_t data[512];
  for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t) (i ^ 0x5A);
  m.tx = data;
  m.tx_sectors = 1;
  m.tx_block = 1;
  issue(ACMD_WRITE_SECTORS, 1, 3, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST04;DR256;TF00;ST90", m.ops);
  TEST_ASSERT_EQUAL_MEMORY(data, img + 3 * 512, 512);
  TEST_ASSERT_EQUAL_UINT32(4, tf_lba());
}

// a write to a read-only file: the data are taken, the command ends with ABRT
static void test_write_read_only() {
  mount(img, IMG_SECTORS, true);
  static uint8_t data[2 * 512];
  memset(data, 0xEE, sizeof(data));
  m.tx = data;
  m.tx_sectors = 2;
  m.tx_block = 1;
  issue(ACMD_WRITE_SECTORS, 2, 7, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST04;DR256;TF00;ST10;DR256;TF04;ST91", m.ops);
  TEST_ASSERT_EQUAL_UINT8(pattern(7, 0), img[7 * 512]);
  TEST_ASSERT_TRUE(m.err);
}

// CHS: the next address after a read, over the end of a track
static void test_read_chs() {
  mount(img, IMG_SECTORS, false);
  uint16_t spt = hdf[0].sectors;
  TEST_ASSERT_EQUAL_UINT16(63, spt);
  // cylinder 0, head 1, the last sector of the track (1-based): LBA 2 * spt - 1, two sectors
  issue(ACMD_READ_SECTORS, 2, spt, 0xA1);
  TEST_ASSERT_EQUAL_UINT(1024, m.rx_bytes);
  TEST_ASSERT_EQUAL_MEMORY(img + (2 * spt - 1) * 512, amiga_rx, 1024);
  // MiST leaves the address of the last sector read: sector 1 of head 2
  TEST_ASSERT_EQUAL_UINT8(1, m.tf[3]);
  TEST_ASSERT_EQUAL_UINT8(2, m.tf[6] & 0x0F);
  TEST_ASSERT_EQUAL_UINT8(0, m.tf[4]);
}

static void test_multiple_without_mode() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_READ_MULTIPLE, 4, 0, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;TF04;ST91", m.ops);
  issue(ACMD_SET_MULTIPLE_MODE, 17, 0, LBA); // more than IDENTIFY word 47 says
  TEST_ASSERT_EQUAL_STRING("TR;ST91", m.ops);
  issue(ACMD_WRITE_MULTIPLE, 4, 0, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;TF04;ST91", m.ops);
}

// no ATAPI (HDD_CDROM 0): PACKET and IDENTIFY PACKET DEVICE end with ABRT, no packet status
static void test_packet_abort() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_PACKET, 0, 0, 0xA0);
  TEST_ASSERT_EQUAL_STRING("TR;TF04;ST91", m.ops);
  issue(ACMD_IDENTIFY_PACKET_DEVICE, 0, 0, 0xA0);
  TEST_ASSERT_EQUAL_STRING("TR;TF04;ST91", m.ops);
  TEST_ASSERT_NULL(strstr(m.ops, "ST2"));
  issue(0x50, 0, 0, 0xA0); // unknown (FORMAT TRACK)
  TEST_ASSERT_EQUAL_STRING("TR;TF04;ST91", m.ops);
}

// the slave of the channel has no file; nothing mounted at all
static void test_not_present() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_IDENTIFY_DEVICE, 0, 0, 0xB0);
  TEST_ASSERT_EQUAL_STRING("TR;ST91", m.ops);
  setUp();
  issue(ACMD_READ_SECTORS, 1, 0, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST91", m.ops);
}

static void test_past_end() {
  mount(img, IMG_SECTORS, false);
  issue(ACMD_READ_SECTORS, 2, IMG_SECTORS - 1, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;TF10;ST91", m.ops);
  issue(ACMD_WRITE_SECTORS, 1, IMG_SECTORS, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;TF10;ST91", m.ops);
  issue(ACMD_READ_SECTORS, 1, IMG_SECTORS - 1, LBA);
  TEST_ASSERT_EQUAL_UINT(512, m.rx_bytes);
  TEST_ASSERT_EQUAL(0, file_grew);
}

// the Amiga stops taking data (a reset): the wait ends, the command ends with an error
static void test_timeout() {
  mount(img, IMG_SECTORS, false);
  m.amiga_gone = true;
  issue(ACMD_READ_SECTORS, 2, 1, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST08;TF00;ST10;DW512;ST08;TF04;ST91", m.ops);
  TEST_ASSERT_TRUE(m.polls >= 100);
  // ide.v takes no task file write while DRQ is up (the block not taken): ERR without its cause
  TEST_ASSERT_EQUAL_UINT8(0, m.tf[1]);
  TEST_ASSERT_TRUE(m.err);
  // a write whose data never come
  m.amiga_gone = true;
  issue(ACMD_WRITE_SECTORS, 1, 1, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST04;TF04;ST91", m.ops);
  // the core was replaced: nothing more to it
  m.amiga_gone = false;
  m.core_gone = true;
  m.busy = true;
  m.tf[7] = ACMD_READ_SECTORS;
  m.ops[0] = 0;
  m.tf[2] = 1;
  m.tf[6] = LBA;
  HandleHDD(CMD_IDECMD, 0, 0);
  TEST_ASSERT_EQUAL_STRING("TR;ST08", m.ops);
}

// a new command instead of the data of a write: no status for the old one (it would end the new one)
static void test_new_command_during_write() {
  mount(img, IMG_SECTORS, false);
  m.new_command = true;
  issue(ACMD_WRITE_SECTORS, 1, 1, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST04", m.ops);
  TEST_ASSERT_TRUE(m.busy);
}

// a reset of the Amiga between the blocks of a READ and the first command after it: the READ stops
// without a status, the new command is still there
static void test_new_command_during_read() {
  mount(img, IMG_SECTORS, false);
  m.reset_after_block = true;
  issue(ACMD_READ_SECTORS, 3, 1, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST08;TF00;ST10;DW512;ST08;TR", m.ops);
  TEST_ASSERT_EQUAL_UINT(512, m.rx_bytes);
  TEST_ASSERT_TRUE(m.busy);
  TEST_ASSERT_EQUAL_HEX8(ACMD_IDENTIFY_DEVICE, m.tf[7]);
  TEST_ASSERT_EQUAL_UINT8(0, m.tf[3]);
}

// an image with an RDB: block 0 goes with the flags of hdd.c (0x12) and the checksum fixed
static void test_real_rdb_flags() {
  memset(img, 0, 512);
  memcpy(img, "RDSK", 4);
  const uint8_t longs[][2] = { { 1, 0x40 }, { 3, 7 }, { 5, 0x17 } }; // SummedLongs, HostID, Flags
  for (unsigned i = 0; i < sizeof(longs) / sizeof(longs[0]); i++) img[4 * longs[i][0] + 3] = longs[i][1];
  img[4 * 4 + 2] = 0x02; // BlockBytes 0x200
  uint32_t sum = 0;
  for (int i = 0; i < 0x40; i++) sum += be32(img + 4 * i);
  uint32_t chk = (uint32_t) -sum;
  for (int b = 0; b < 4; b++) img[8 + b] = chk >> (24 - 8 * b);
  mount(img, IMG_SECTORS, false);
  TEST_ASSERT_EQUAL(HDF_FILE, hdf[0].type);
  issue(ACMD_READ_SECTORS, 2, 0, LBA);
  TEST_ASSERT_EQUAL_UINT(1024, m.rx_bytes);
  TEST_ASSERT_EQUAL_MEMORY("RDSK", amiga_rx, 4);
  TEST_ASSERT_EQUAL_UINT32(0x12, be32(amiga_rx + 20));
  sum = 0;
  for (int i = 0; i < 0x40; i++) sum += be32(amiga_rx + 4 * i);
  TEST_ASSERT_EQUAL_UINT32(0, sum);
  TEST_ASSERT_EQUAL_MEMORY(img + 512, amiga_rx + 512, 512);
  TEST_ASSERT_EQUAL_UINT32(0x17, be32(img + 20)); // the file is not changed
}

// an SD card error: UNC and the end, before the data of the block (the error register is taken: BSY)
static void test_read_error() {
  mount(img, IMG_SECTORS, false);
  fail_sector = 2;
  issue(ACMD_READ_SECTORS, 3, 1, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST08;TF00;ST10;DW512;ST08;TR;TF00;ST10;TF40;ST91", m.ops);
  TEST_ASSERT_EQUAL_UINT(512, m.rx_bytes);
  TEST_ASSERT_EQUAL_HEX8(0x40, m.tf[1]);
  TEST_ASSERT_EQUAL_UINT32(2, tf_lba()); // the address of the failed sector
  TEST_ASSERT_TRUE(m.err);
  TEST_ASSERT_FALSE(m.busy);
  // READ MULTIPLE: the second block of 4 fails, the first came whole
  issue(ACMD_SET_MULTIPLE_MODE, 4, 0, LBA);
  fail_sector = 6;
  issue(ACMD_READ_MULTIPLE, 8, 1, LBA);
  TEST_ASSERT_EQUAL_UINT(4 * 512, m.rx_bytes);
  TEST_ASSERT_EQUAL_MEMORY(img + 512, amiga_rx, 4 * 512);
  TEST_ASSERT_EQUAL_HEX8(0x40, m.tf[1]);
  TEST_ASSERT_EQUAL_UINT32(5, tf_lba()); // the first sector of the failed block
  TEST_ASSERT_EQUAL_HEX8(IDE_STATUS_END | IDE_STATUS_IRQ | IDE_STATUS_ERR, m.last_status);
  // READ VERIFY, and block 0 of an RDB image (read on its own path)
  issue(ACMD_READ_VERIFY_SECTORS, 8, 1, LBA); // sectors 1..5 fine, 6 fails
  TEST_ASSERT_EQUAL_STRING("TR;TF00;TF00;TF00;TF00;TF00;TF00;TF40;ST91", m.ops);
  TEST_ASSERT_EQUAL_UINT32(6, tf_lba());
  fail_sector = 0;
  issue(ACMD_READ_SECTORS, 1, 0, LBA);
  TEST_ASSERT_EQUAL_STRING("TR;ST08;TF00;ST10;TF40;ST91", m.ops);
  TEST_ASSERT_EQUAL_UINT(0, m.rx_bytes);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_struct_sizes);
  RUN_TEST(test_chs2lba);
  RUN_TEST(test_geometry);
  RUN_TEST(test_fake_rdb);
  RUN_TEST(test_hdf_types);
  RUN_TEST(test_identify);
  RUN_TEST(test_read_sectors);
  RUN_TEST(test_read_multiple_256);
  RUN_TEST(test_write_multiple);
  RUN_TEST(test_write_sectors);
  RUN_TEST(test_write_read_only);
  RUN_TEST(test_read_chs);
  RUN_TEST(test_multiple_without_mode);
  RUN_TEST(test_packet_abort);
  RUN_TEST(test_not_present);
  RUN_TEST(test_past_end);
  RUN_TEST(test_timeout);
  RUN_TEST(test_new_command_during_write);
  RUN_TEST(test_new_command_during_read);
  RUN_TEST(test_real_rdb_flags);
  RUN_TEST(test_read_error);
  return UNITY_END();
}
