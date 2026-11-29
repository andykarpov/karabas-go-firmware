// Unicard MZFREPO engine (lib/common/unicard.c) on a temporary directory (POSIX), and the prefetch
// of the sharpmz core: a model of its unicard.v (pairs, consumed, the status / data buffers) driving
// uc_xfer() must give the CPU exactly what the engine gives when driven port by port.
#define _DEFAULT_SOURCE
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "unity.h"
#include "unicard.h"

// ---------------------------------------------------------------- POSIX ops (two engines: two handle sets)

static char roots[2][256];
#define root roots[cur]

typedef struct {
  FILE *f;
  char names[64][300];
  int n, i;
  bool dopen;
} fsh_t;
static fsh_t H[2];
static int cur;   // the handle set of the engine being called

static void host(const char *p, char *out) { snprintf(out, 600, "%s%s", root, p); }

static int p_open(const char *path, uint8_t m) {
  char h[600]; host(path, h);
  struct stat st;
  bool ex = stat(h, &st) == 0;
  if (ex && S_ISDIR(st.st_mode)) return 7;
  if ((m & 0x04) && ex) return 8;
  const char *mode;
  if (m & 0x08) mode = (m & 0x01) ? "w+b" : "wb";
  else if ((m & 0x04) || ((m & 0x10) && !ex)) mode = (m & 0x01) ? "w+b" : "wb";
  else { if (!ex) return 4; mode = (m & 0x02) ? "r+b" : "rb"; }
  H[cur].f = fopen(h, mode);
  return H[cur].f ? 0 : 1;
}
static int p_read(uint8_t *b, unsigned n, unsigned *got) { *got = (unsigned) fread(b, 1, n, H[cur].f); return 0; }
static int p_write(const uint8_t *b, unsigned n, unsigned *put) { *put = (unsigned) fwrite(b, 1, n, H[cur].f); return 0; }
static int p_seek(uint32_t pos) { return fseek(H[cur].f, pos, SEEK_SET) ? 1 : 0; }
static uint32_t p_tell(void) { return (uint32_t) ftell(H[cur].f); }
static uint32_t p_size(void) { long p = ftell(H[cur].f); fseek(H[cur].f, 0, SEEK_END); long s = ftell(H[cur].f); fseek(H[cur].f, p, SEEK_SET); return (uint32_t) s; }
static int p_trunc(void) { return ftruncate(fileno(H[cur].f), ftell(H[cur].f)) ? 1 : 0; }
static int p_sync(void) { fflush(H[cur].f); return 0; }
static void p_close(void) { fclose(H[cur].f); H[cur].f = NULL; }
static int cmpn(const void *a, const void *b) { return strcmp(a, b); }
static int p_opendir(const char *path) {
  char h[600]; host(path, h);
  DIR *d = opendir(h);
  if (!d) return 5;
  fsh_t *x = &H[cur];
  x->n = x->i = 0;
  struct dirent *de;
  while ((de = readdir(d)) && x->n < 64) {
    if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
    snprintf(x->names[x->n++], 300, "%s/%s", path[1] ? path : "", de->d_name);
  }
  closedir(d);
  qsort(x->names, (size_t) x->n, 300, cmpn);
  x->dopen = true;
  return 0;
}
static int p_stat(const char *path, uc_entry_t *e) {
  char h[600]; host(path, h);
  struct stat st;
  if (stat(h, &st)) return 4;
  memset(e, 0, sizeof(*e));
  const char *s = strrchr(path, '/');
  snprintf(e->name, sizeof(e->name), "%s", s ? s + 1 : path);
  e->attr = S_ISDIR(st.st_mode) ? 0x10 : 0;
  e->size = S_ISDIR(st.st_mode) ? 0 : (uint32_t) st.st_size;
  e->date = (uint16_t)((46 << 9) | (11 << 5) | 28);
  return 0;
}
static int p_readdir(uc_entry_t *e) {
  fsh_t *x = &H[cur];
  if (x->i >= x->n) return -1;
  return p_stat(x->names[x->i++], e) ? -1 : 0;
}
static void p_closedir(void) { H[cur].dopen = false; }
static int p_unlink(const char *path) { char h[600]; host(path, h); return remove(h) ? 4 : 0; }
static int p_rename(const char *a, const char *b) { char x[600], y[600]; host(a, x); host(b, y); return rename(x, y) ? 4 : 0; }
static int p_mkdir(const char *path) { char h[600]; host(path, h); return mkdir(h, 0777) ? 8 : 0; }
static int p_utime(const char *path, uint16_t d, uint16_t t) { (void) d; (void) t; uc_entry_t e; return p_stat(path, &e); }
static int p_getfree(uint32_t *t, uint32_t *f) { *t = 1000000; *f = 500000; return 0; }
static void p_rtc_get(uint8_t t[6]) { uint8_t v[6] = { 28, 11, 46, 23, 59, 30 }; memcpy(t, v, 6); }
static char mounted[8][256];
static void p_mount(uint8_t d, const char *path) { snprintf(mounted[d], 256, "%s", path); }
static uint8_t p_pc(void) { return 0; }

static const uc_ops_t OPS = {
  p_open, p_read, p_write, p_seek, p_tell, p_size, p_trunc, p_sync, p_close,
  p_opendir, p_readdir, p_closedir, p_stat, p_unlink, p_rename, p_mkdir, p_utime, p_getfree,
  p_rtc_get, NULL, p_mount, p_pc
};

// ---------------------------------------------------------------- the core model (unicard.v)

typedef struct {
  uc_t u;
  uint8_t req[512];
  uint16_t k;            // pairs
  uint8_t resp[512];
  uint16_t dlen, dptr, cons;
  int sidx;
  int calls;
} core_t;

static void core_call(core_t *c) {
  c->req[0] = (uint8_t) c->cons; c->req[1] = (uint8_t)(c->cons >> 8);
  cur = 1;
  uint16_t n = uc_xfer(&c->u, c->req, (uint16_t)(2 + 2 * c->k), c->resp, 512);
  c->dlen = (uint16_t)(n - 4); c->dptr = 0; c->cons = 0; c->k = 0; c->sidx = 0;
  c->calls++;
}
static void core_out(core_t *c, uint8_t port, uint8_t v) {
  if (c->k == 255) core_call(c);
  c->req[2 + 2 * c->k] = port; c->req[3 + 2 * c->k] = v; c->k++;
  c->sidx = 0;
}
static uint8_t core_in(core_t *c, uint8_t port) {
  if (port) {
    if (c->k || c->dptr >= c->dlen) core_call(c);
    c->sidx = 0;
    c->cons++;
    return c->resp[4 + c->dptr++];
  }
  if (c->sidx == 0) { core_call(c); c->sidx = 1; return c->resp[0]; }
  if (c->sidx >= 4) return 0;
  return c->resp[c->sidx++];
}

// the reference: the engine port by port
static uc_t ref;
static core_t core;
static uint8_t ref_out_v(uint8_t p, uint8_t v) { cur = 0; uc_out(&ref, p, v); return 0; }
static void both_out(uint8_t p, uint8_t v) { ref_out_v(p, v); core_out(&core, p, v); }
static int mism;
static uint8_t both_in(uint8_t p) {
  cur = 0;
  uint8_t a = uc_in(&ref, p);
  uint8_t b = core_in(&core, p);
  if (a != b && mism++ < 10) printf("mismatch port %u: ref %02X core %02X\n", 0x50 + p, a, b);
  return a;
}
static void both_str(const char *s, uint8_t end) { while (*s) both_out(1, (uint8_t) *s++); both_out(1, end); }
static void status4(uint8_t *st) { for (int i = 0; i < 4; i++) st[i] = both_in(0); }

// ---------------------------------------------------------------- files

static void put_file(const char *p, const void *b, size_t n) {
  char h[600]; host(p, h);
  FILE *f = fopen(h, "wb"); fwrite(b, 1, n, f); fclose(f);
}

static void make_tree(void) {
  strcpy(root, "/tmp/test_unicard_XXXXXX");
  TEST_ASSERT_NOT_NULL(mkdtemp(root));
  char h[600];
  host("/unicard", h); mkdir(h, 0777);
  host("/games", h); mkdir(h, 0777);
  put_file("/aaa.txt", "first file", 10);                      // a file sorts first in the root
  put_file("/unicard/mzfloader.cfg", "/unicard/mgr800.mzf\r", 20);
  static uint8_t mzf[128 + 300];
  for (int i = 0; i < (int) sizeof(mzf); i++) mzf[i] = (uint8_t)(i * 7 + 3);
  mzf[18] = 300 & 0xFF; mzf[19] = 300 >> 8;
  put_file("/unicard/mgr800.mzf", mzf, sizeof(mzf));
  for (int i = 0; i < 20; i++) { char n[64]; snprintf(n, 64, "/games/game%02d.mzf", i); put_file(n, mzf, 100 + i); }
  put_file("/games/a_name_that_is_much_longer_than_32_bytes.mzf", "x", 1);
}

void setUp(void) {
  cur = 0; make_tree();
  cur = 1; make_tree();
  memset(H, 0, sizeof(H)); memset(mounted, 0, sizeof(mounted));
  cur = 0; uc_init(&ref, &OPS);
  memset(&core, 0, sizeof(core)); cur = 1; uc_init(&core.u, &OPS);
  mism = 0;
}

void tearDown(void) {
  for (int i = 0; i < 2; i++) {
    char cmd[700]; snprintf(cmd, sizeof(cmd), "rm -rf '%s'", roots[i]);
    if (strncmp(roots[i], "/tmp/test_unicard_", 18) == 0) TEST_ASSERT_EQUAL(0, system(cmd));
  }
}

// UNIBOOT: RESET, ASCII, the 4 status bytes must be 00 01 00 00
static void test_reset_status(void) {
  uint8_t st[4];
  both_out(0, 0x00); both_out(0, 0x01);
  status4(st);
  TEST_ASSERT_EQUAL_HEX8(0x00, st[0]); TEST_ASSERT_EQUAL_HEX8(0x01, st[1]);
  TEST_ASSERT_EQUAL_HEX8(0x00, st[2]); TEST_ASSERT_EQUAL_HEX8(0x00, st[3]);
  TEST_ASSERT_EQUAL_HEX8(0x00, both_in(0));   // parked
  TEST_ASSERT_EQUAL(0, mism);
}

// SC3SROM: the cfg, then the manager: 128 + size bytes with no EOF, one more byte = 00 and EOF
static void test_boot_chain(void) {
  uint8_t st[4], line[64];
  both_out(0, 0x00); both_out(0, 0x01);
  both_out(0, 0x50); both_out(1, 0x01); both_str("/unicard/mzfloader.cfg", 0x00);
  TEST_ASSERT_EQUAL_HEX8(0x08, both_in(0) & 0x88);
  int n = 0; uint8_t c;
  while ((c = both_in(1)) >= 0x20) line[n++] = c;
  line[n] = 0;
  TEST_ASSERT_EQUAL_STRING("/unicard/mgr800.mzf", (char *) line);
  both_out(0, 0x54);
  both_out(0, 0x50); both_out(1, 0x01); both_str((char *) line, 0x0D);
  TEST_ASSERT_EQUAL_HEX8(0x08, both_in(0) & 0x88);
  uint8_t hdr[128];
  for (int i = 0; i < 128; i++) hdr[i] = both_in(1);
  int size = hdr[18] | (hdr[19] << 8);
  TEST_ASSERT_EQUAL(300, size);
  for (int i = 0; i < size; i++) TEST_ASSERT_EQUAL_HEX8((uint8_t)((128 + i) * 7 + 3), both_in(1));
  status4(st);
  TEST_ASSERT_EQUAL_HEX8(0x00, st[0] & 0xA0);   // no ERROR, no EOF after exactly the file
  TEST_ASSERT_EQUAL_HEX8(0x00, both_in(1));
  status4(st);
  TEST_ASSERT_EQUAL_HEX8(0x20, st[0] & 0xA0);   // EOF after the read past the end
  both_out(0, 0x54);
  TEST_ASSERT_EQUAL(0, mism);
}

// REV text ends with 0D, the read after it is 00 with ERROR
static void test_rev(void) {
  both_out(0, 0x05);
  TEST_ASSERT_EQUAL_HEX8(0x02, both_in(0) & 0x83);
  char s[64]; int n = 0; uint8_t c;
  while ((c = both_in(1)) != 0) s[n++] = (char) c;
  s[n] = 0;
  TEST_ASSERT_EQUAL_STRING("Karabas Unicard v0.26\r", s);
  TEST_ASSERT_EQUAL_HEX8(0x80, both_in(0) & 0x80);
  TEST_ASSERT_EQUAL(0, mism);
}

// READDIR of the root: a directory comes first though a file sorts first; 55-byte records
static void test_readdir_root(void) {
  both_out(0, 0x41); both_str("/", 0x0D);
  uint8_t st0 = both_in(0);
  TEST_ASSERT_EQUAL_HEX8(0x04, st0 & 0x84);
  uint8_t rec[55];
  char names[8][40]; int k = 0;
  while (k < 8) {
    for (int i = 0; i < 55; i++) rec[i] = both_in(1);
    memcpy(names[k], rec + 23, 32); names[k][rec[22]] = 0;
    if (k == 0) TEST_ASSERT_EQUAL_HEX8(0x10, rec[8]);
    k++;
    if (!(both_in(0) & 0x04)) break;
  }
  TEST_ASSERT_EQUAL(3, k);   // games (hoisted, not repeated later), aaa.txt, unicard
  TEST_ASSERT_EQUAL_STRING("games", names[0]);
  TEST_ASSERT_EQUAL_STRING("aaa.txt", names[1]);
  TEST_ASSERT_EQUAL_STRING("unicard", names[2]);
  TEST_ASSERT_EQUAL(0, mism);
}

// FILELIST of a directory: text entries, long names skipped, listing across several XFERs
static void test_filelist(void) {
  both_out(0, 0x42); both_str("/games", 0x0D);
  char buf[2048]; int n = 0;
  for (;;) {
    uint8_t st = both_in(0);
    if (!(st & 0x04)) break;
    uint8_t c = both_in(1);
    buf[n++] = (char) c;
    if (n >= 2047) break;
  }
  buf[n] = 0;
  TEST_ASSERT_NOT_NULL(strstr(buf, "game00.mzf\r100\r"));
  TEST_ASSERT_NOT_NULL(strstr(buf, "game19.mzf\r119\r"));
  TEST_ASSERT_NULL(strstr(buf, "a_name_that"));
  TEST_ASSERT_EQUAL(0, mism);
}

// a file written through port 51, then read back with SEEK / TELL / SIZE
static void test_write_read(void) {
  both_out(0, 0x50); both_out(1, 0x0B); both_str("/games/new.dat", 0x0D);   // read | write | create always
  TEST_ASSERT_EQUAL_HEX8(0x18, both_in(0) & 0x98);
  for (int i = 0; i < 700; i++) both_out(1, (uint8_t) i);
  both_out(0, 0x56);
  uint8_t sz[4]; for (int i = 0; i < 4; i++) sz[i] = both_in(1);
  TEST_ASSERT_EQUAL(700, sz[0] | (sz[1] << 8));
  both_out(0, 0x51); both_out(1, 0); both_out(1, 10); both_out(1, 0); both_out(1, 0); both_out(1, 0);
  for (int i = 10; i < 600; i++) TEST_ASSERT_EQUAL_HEX8((uint8_t) i, both_in(1));
  both_out(0, 0x55);
  uint8_t t[4]; for (int i = 0; i < 4; i++) t[i] = both_in(1);
  TEST_ASSERT_EQUAL(600, t[0] | (t[1] << 8));
  both_out(0, 0x54);
  char h[600]; cur = 0; host("/games/new.dat", h);
  struct stat s; TEST_ASSERT_EQUAL(0, stat(h, &s)); TEST_ASSERT_EQUAL(700, s.st_size);
  TEST_ASSERT_EQUAL(0, mism);
}

// CHDIR / GETCWD, STAT, FDDMOUNT
static void test_misc(void) {
  both_out(0, 0x21); both_str("games", 0x0D);
  TEST_ASSERT_EQUAL_HEX8(0x00, both_in(0) & 0x80);
  both_out(0, 0x22);
  char s[64]; int n = 0; uint8_t c;
  while ((c = both_in(1)) != 0) s[n++] = (char) c;
  s[n] = 0;
  TEST_ASSERT_EQUAL_STRING("0:/games\r", s);
  both_out(0, 0x21); both_str("../..", 0x0D);
  TEST_ASSERT_EQUAL_HEX8(0x80, both_in(0) & 0x80);   // above the root
  both_out(0, 0x30); both_str("game03.mzf", 0x0D);
  uint8_t rec[55]; for (int i = 0; i < 55; i++) rec[i] = both_in(1);
  TEST_ASSERT_EQUAL(103, rec[0]);
  TEST_ASSERT_EQUAL_STRING("GAME03.MZF", (char *) rec + 9);
  both_out(0, 0x10); both_out(1, 0); both_str("/games/disk.dsk", 0x0D);
  TEST_ASSERT_EQUAL_HEX8(0x00, both_in(0) & 0x81);
  TEST_ASSERT_EQUAL_STRING("/games/disk.dsk", mounted[0]);
  // Manager V2.11b: the path from GETCWD, with the volume
  both_out(0, 0x10); both_out(1, 1); both_str("0:/games/disk.dsk", 0x0D);
  TEST_ASSERT_EQUAL_STRING("/games/disk.dsk", mounted[1]);
  both_out(0, 0x21); both_str("0:/", 0x0D);
  TEST_ASSERT_EQUAL_HEX8(0x00, both_in(0) & 0x80);
  TEST_ASSERT_EQUAL(0, mism);
}

// a long random mix through both: the prefetch never shows
static void test_random_equal(void) {
  srand(12345);
  const char *files[] = { "/unicard/mgr800.mzf", "/games/game05.mzf", "/aaa.txt", "/nope.bin" };
  for (int step = 0; step < 400; step++) {
    int a = rand() % 10;
    switch (a) {
      case 0: both_out(0, 0x50); both_out(1, 0x01); both_str(files[rand() % 4], 0x0D); break;
      case 1: case 2: case 3: { int m = rand() % 300; for (int i = 0; i < m; i++) both_in(1); break; }
      case 4: for (int i = 0; i < 1 + rand() % 6; i++) both_in(0); break;
      case 5: both_out(0, 0x51); both_out(1, (uint8_t)(rand() % 4)); for (int i = 0; i < 4; i++) both_out(1, i == 0 ? (uint8_t)(rand() % 200) : 0); break;
      case 6: both_out(0, 0x41 + rand() % 2); both_str(rand() % 2 ? "/games" : "/", 0x0D); break;
      case 7: both_out(0, (uint8_t)(0x55 + rand() % 2)); break;
      case 8: both_out(0, 0x43); break;
      default: both_out(0, 0x54); break;
    }
  }
  printf("random: %d XFER calls\n", core.calls);
  TEST_ASSERT_EQUAL(0, mism);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_reset_status);
  RUN_TEST(test_boot_chain);
  RUN_TEST(test_rev);
  RUN_TEST(test_readdir_root);
  RUN_TEST(test_filelist);
  RUN_TEST(test_write_read);
  RUN_TEST(test_misc);
  RUN_TEST(test_random_equal);
  return UNITY_END();
}
