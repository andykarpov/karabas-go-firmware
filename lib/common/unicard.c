// Unicard MZFREPO engine (see unicard.h). Written from the behaviour description in
// karabas-go-core-sharpmz docs/MZFREPO.md; Unicard3 v0.26 flavour.
#include "unicard.h"

#include <stdio.h>
#include <string.h>

enum { PH_DONE = 0, PH_PARAM = 1, PH_OUT = 2 };
enum { E_OK = 0, E_ERR = 1 };
enum { FR_OK_ = 0, FR_DISK_ERR_ = 1, FR_NO_FILE_ = 4, FR_NO_PATH_ = 5, FR_INVALID_PARAMETER_ = 19 };

#define ST_BUSY 0x01
#define ST_OUT 0x02
#define ST_DIR 0x04
#define ST_RFILE 0x08
#define ST_WFILE 0x10
#define ST_EOF 0x20
#define ST_ERR 0x80

#define FA_READ_ 0x01
#define FA_WRITE_ 0x02
#define FA_CNV 0x20

#define REV_TEXT "Karabas Unicard v0.26"
#define DATA_MAX 508

// ---------------------------------------------------------------- SharpASCII

// ASCII 5E..7E -> Sharp (the rest above 5D: a space)
static const uint8_t a2s_hi[] = {
  0x8B, 0x90, 0x93,                                                  // ^ _ `
  0xA1, 0x9A, 0x9F, 0x9C, 0x92, 0xAA, 0x97, 0x98, 0xA6, 0xAF, 0xA9, 0xB8, 0xB3,   // a..m
  0xB0, 0xB7, 0x9E, 0xA0, 0x9D, 0xA4, 0x96, 0xA5, 0xAB, 0xA3, 0x9B, 0xBD, 0xA2,   // n..z
  0xBE, 0xC0, 0x80, 0x94                                             // { | } ~
};

uint8_t uc_ascii_to_sharp(uint8_t c) {
  if (c <= 0x5D) return c;
  if (c <= 0x7E) return a2s_hi[c - 0x5E];
  return 0x20;
}

uint8_t uc_sharp_to_ascii(uint8_t c) {
  if (c <= 0x5D) return c;
  for (unsigned i = 0; i < sizeof(a2s_hi); i++) if (a2s_hi[i] == c) return (uint8_t)(0x5E + i);
  return 0x20;
}

// ---------------------------------------------------------------- paths

// path (absolute or relative to cwd) -> normalised absolute; false: it climbs above the root
static bool norm_path(const char *cwd, const char *p, char *out) {
  char tmp[UC_PATH_MAX * 2];
  if (!p[0]) { strcpy(out, "/"); return true; }   // an empty path is the root
  // a FatFs volume "0:" (uc3: GETCWD gives "0:/a", and Manager V2.11b builds FDDMOUNT paths from it)
  bool vol = p[0] >= '0' && p[0] <= '9' && p[1] == ':';
  if (vol) p += 2;
  if (vol || p[0] == '/' || p[0] == '\\') snprintf(tmp, sizeof(tmp), "/%s", p);
  else snprintf(tmp, sizeof(tmp), "%s/%s", cwd, p);
  size_t n = 0;
  out[0] = 0;
  const char *s = tmp;
  while (*s) {
    while (*s == '/' || *s == '\\') s++;
    const char *e = s;
    while (*e && *e != '/' && *e != '\\') e++;
    size_t l = (size_t)(e - s);
    if (l == 0) break;
    if (l == 1 && s[0] == '.') { s = e; continue; }
    if (l == 2 && s[0] == '.' && s[1] == '.') {
      if (n == 0) return false;
      while (n > 0 && out[n - 1] != '/') n--;
      if (n > 0) n--;
      out[n] = 0;
      s = e;
      continue;
    }
    if (n + 1 + l >= UC_PATH_MAX) return false;
    out[n++] = '/';
    memcpy(out + n, s, l);
    n += l;
    out[n] = 0;
    s = e;
  }
  if (n == 0) strcpy(out, "/");
  return true;
}

static bool is_root(const char *p) { return p[0] == '/' && p[1] == 0; }

// ---------------------------------------------------------------- output

static void out_begin(uc_t *u, bool text) {
  u->s.out_n = u->s.out_i = 0;
  u->s.out_text = text;
}

static void out_bytes(uc_t *u, const void *b, unsigned n) {
  if (u->s.out_n + n > sizeof(u->s.out)) n = sizeof(u->s.out) - u->s.out_n;
  memcpy(u->s.out + u->s.out_n, b, n);
  u->s.out_n += n;
}

static void out_dword(uc_t *u, uint32_t v) {
  uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
  out_bytes(u, b, 4);
}

static void out_done(uc_t *u) {
  u->s.phase = u->s.out_n ? PH_OUT : PH_DONE;
  u->s.err = E_OK;
}

// ---------------------------------------------------------------- directory entries

// the 55-byte FILINFO record (uc3: the upper case 8.3 alias and always the long name)
static void put_alias(uint8_t *d, const uc_entry_t *e) {
  const char *a = e->alt[0] ? e->alt : e->name;
  size_t i = 0;
  for (; a[i] && i < 12; i++) {
    char c = a[i];
    d[i] = (uint8_t)((c >= 'a' && c <= 'z') ? c - 32 : c);
  }
  for (; i < 13; i++) d[i] = 0;
}

static void entry_record(uint8_t *d, const uc_entry_t *e) {
  memset(d, 0, 55);
  d[0] = (uint8_t)e->size; d[1] = (uint8_t)(e->size >> 8); d[2] = (uint8_t)(e->size >> 16); d[3] = (uint8_t)(e->size >> 24);
  d[4] = (uint8_t)e->date; d[5] = (uint8_t)(e->date >> 8);
  d[6] = (uint8_t)e->time; d[7] = (uint8_t)(e->time >> 8);
  d[8] = (e->attr & 0x10) ? 0x10 : 0x00;
  put_alias(d + 9, e);
  size_t l = strlen(e->name);
  if (l > 31) l = 31;
  d[22] = (uint8_t)l;
  memcpy(d + 23, e->name, l);
}

static unsigned entry_text(uint8_t *d, const uc_entry_t *e) {
  int n;
  if (e->attr & 0x10) n = snprintf((char *) d, 64, "%s/\r0\r", e->name);
  else n = snprintf((char *) d, 64, "%s\r%lu\r", e->name, (unsigned long) e->size);
  return n < 0 ? 0 : (n > 63 ? 63 : (unsigned) n);
}

static void dir_close(uc_t *u) {
  if (u->s.dir_open) u->ops->closedir();
  u->s.dir_open = false;
  u->s.ent_n = u->s.ent_i = 0;
}

// the next raw entry of the open directory, the hoisted one skipped; false at the end
static bool dir_raw_next(uc_t *u, uc_entry_t *e) {
  for (;;) {
    if (u->ops->readdir(e) != 0) return false;
    u->s.dir_raw++;
    if (u->s.hoist && !strcmp(e->name, u->s.hoisted.name)) continue;
    return true;
  }
}

// loads the next entry of the listing into ent; at the end the directory closes
static void dir_load(uc_t *u) {
  uc_entry_t e;
  u->s.ent_n = u->s.ent_i = 0;
  u->s.cmd = u->s.dir_text ? 0x42 : 0x41;
  for (;;) {
    if (u->s.hoist && !u->s.hoist_done) { e = u->s.hoisted; u->s.hoist_done = true; }
    else if (!dir_raw_next(u, &e)) { dir_close(u); return; }
    if (strlen(e.name) >= 32) continue;   // names of 32 bytes and more are not listed
    break;
  }
  if (u->s.dir_text) u->s.ent_n = (uint8_t) entry_text(u->s.ent, &e);
  else { entry_record(u->s.ent, &e); u->s.ent_n = 55; }
}

// opens path for READDIR / FILELIST; root: a directory goes first when a file would be first
static int dir_start(uc_t *u, const char *path, bool text) {
  dir_close(u);
  int r = u->ops->opendir(path);
  if (r != 0) return r;
  u->s.dir_open = true;
  u->s.dir_text = text;
  u->s.dir_raw = 0;
  u->s.hoist = u->s.hoist_done = false;
  strcpy(u->s.dir_path, path);
  if (is_root(path)) {
    uc_entry_t e;
    if (u->ops->readdir(&e) == 0 && !(e.attr & 0x10)) {
      while (u->ops->readdir(&e) == 0) {
        if ((e.attr & 0x10) && strlen(e.name) < 32) { u->s.hoisted = e; u->s.hoist = true; break; }
      }
    }
    u->ops->closedir();
    r = u->ops->opendir(path);
    if (r != 0) { u->s.dir_open = false; return r; }
  }
  dir_load(u);
  return 0;
}

static void file_close(uc_t *u) {
  if (u->s.file_open) { u->ops->sync(); u->ops->close(); }
  u->s.file_open = false;
  u->s.eof = false;
}

// ---------------------------------------------------------------- commands

static const char *cmd_format(uint8_t c) {
  switch (c) {
    case 0x10: return "BS";
    case 0x21: case 0x30: case 0x31: case 0x40: case 0x41: case 0x42: return "S";
    case 0x32: return "BBS";
    case 0x33: return "BBBBBBS";
    case 0x34: return "SS";
    case 0x50: return "BS";
    case 0x51: return "BBBBB";
    case 0x60: case 0x61: return "BBB";
    default: return NULL;
  }
}

static uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24); }

// the k-th string parameter (strings are NUL ended in par, after the bytes before them)
static const char *par_str(uc_t *u, int k) {
  const char *f = u->s.fmt;
  unsigned p = 0;
  int sk = 0;
  for (; *f; f++) {
    if (*f == 'B') p++;
    else {
      if (sk == k) return (const char *) u->s.par + p;
      p += (unsigned) strlen((const char *) u->s.par + p) + 1;
      sk++;
    }
  }
  return "";
}

static void set_res(uc_t *u, int r) {
  u->s.ff_res = (uint8_t) r;
  u->s.err = r ? E_ERR : E_OK;
  u->s.phase = PH_DONE;
}

static void run(uc_t *u) {
  char p1[UC_PATH_MAX], p2[UC_PATH_MAX];
  const uint8_t *b = u->s.par;
  uc_entry_t e;
  switch (u->s.cmd) {
    case 0x10: {   // FDDMOUNT drive, path
      u->s.phase = PH_DONE;
      if (b[0] > 7) { u->s.err = E_ERR; u->s.ff_res = FR_INVALID_PARAMETER_; return; }
      const char *s = par_str(u, 0);
      if (!s[0]) p1[0] = 0;
      else if (!norm_path(u->s.cwd, s, p1)) { u->s.err = E_OK; return; }
      if (u->ops->mount) u->ops->mount(b[0], p1);
      u->s.err = E_OK;
      return;
    }
    case 0x21:     // CHDIR
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_PATH_); return; }
      if (!is_root(p1) && (u->ops->stat(p1, &e) != 0 || !(e.attr & 0x10))) { set_res(u, FR_NO_PATH_); return; }
      strcpy(u->s.cwd, p1);
      set_res(u, 0);
      return;
    case 0x30:     // STAT
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_FILE_); return; }
      { int r = u->ops->stat(p1, &e); if (r) { set_res(u, r); return; } }
      out_begin(u, false);
      { uint8_t d[55]; entry_record(d, &e); out_bytes(u, d, 55); }
      u->s.ff_res = 0;
      out_done(u);
      return;
    case 0x31:     // UNLINK
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_FILE_); return; }
      set_res(u, u->ops->unlink(p1));
      return;
    case 0x32:     // CHMOD: only the path is checked
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_FILE_); return; }
      set_res(u, u->ops->stat(p1, &e));
      return;
    case 0x33: {   // UTIME day, month, year-1980, hour, minute, second, path
      if (b[0] < 1 || b[0] > 31 || b[1] < 1 || b[1] > 12 || b[3] > 23 || b[4] > 59 || b[5] > 59) { set_res(u, FR_INVALID_PARAMETER_); return; }
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_FILE_); return; }
      uint16_t d = (uint16_t)((b[2] << 9) | (b[1] << 5) | b[0]);
      uint16_t t = (uint16_t)((b[3] << 11) | (b[4] << 5) | (b[5] / 2));
      set_res(u, u->ops->utime(p1, d, t));
      return;
    }
    case 0x34:     // RENAME
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_FILE_); return; }
      if (!norm_path(u->s.cwd, par_str(u, 1), p2)) { set_res(u, FR_NO_PATH_); return; }
      set_res(u, u->ops->rename(p1, p2));
      return;
    case 0x40:     // MKDIR
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_PATH_); return; }
      set_res(u, u->ops->mkdir(p1));
      return;
    case 0x41: case 0x42: {   // READDIR / FILELIST
      file_close(u);
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_PATH_); return; }
      int r = dir_start(u, p1, u->s.cmd == 0x42);
      set_res(u, r);
      return;
    }
    case 0x50: {   // OPEN mode, path (file and directory were closed at the command byte)
      uint8_t m = b[0];
      if (!norm_path(u->s.cwd, par_str(u, 0), p1)) { set_res(u, FR_NO_PATH_); return; }
      uint8_t fa = m & (uint8_t) ~FA_CNV;
      if (!(fa & (FA_READ_ | FA_WRITE_))) fa |= FA_READ_;
      int r = u->ops->open(p1, fa);
      if (r) { set_res(u, r); return; }
      u->s.file_open = true;
      u->s.file_mode = m;
      u->s.eof = false;
      set_res(u, 0);
      return;
    }
    case 0x51: {   // SEEK mode, offset
      if (!u->s.file_open) { u->s.err = E_ERR; u->s.phase = PH_DONE; return; }
      uint32_t off = le32(b + 1), pos = u->ops->tell(), sz = u->ops->size(), to;
      switch (b[0]) {
        case 0: to = off; break;
        case 1: to = off > sz ? 0 : sz - off; break;
        case 2: to = pos + off; break;
        case 3: to = off > pos ? 0 : pos - off; break;
        default: set_res(u, FR_INVALID_PARAMETER_); return;
      }
      int r = u->ops->seek(to);
      if (!r) u->s.eof = false;
      set_res(u, r);
      return;
    }
    case 0x60: case 0x61: {   // RTCSETD day, month, year-1980 / RTCSETT hour, minute, second
      uint8_t t[6] = { 0 };
      if (u->s.cmd == 0x60) { t[0] = b[0]; t[1] = b[1]; t[2] = b[2]; }
      else { t[3] = b[0]; t[4] = b[1]; t[5] = b[2]; }
      if (u->ops->rtc_set) u->ops->rtc_set(t, u->s.cmd == 0x60);
      u->s.err = E_OK; u->s.phase = PH_DONE;
      return;
    }
    default:
      u->s.err = E_ERR; u->s.phase = PH_DONE;
  }
}

// a command byte (port 50)
static void command(uc_t *u, uint8_t c) {
  if (c == 0x03) return;   // STSR: only the status pointer (reset by the caller)
  u->s.cmd = c;
  u->s.err = E_ERR;
  const char *f = cmd_format(c);
  if (f) {
    if (c == 0x50) { file_close(u); dir_close(u); }   // OPEN closes at the command byte
    u->s.fmt = f;
    u->s.fmt_i = 0;
    u->s.plen = 0;
    unsigned ns = 0;
    for (const char *q = f; *q; q++) if (*q == 'S') ns++;
    u->s.pfree = (uint8_t)(255 - ns);
    u->s.phase = PH_PARAM;
    u->s.err = E_OK;
    return;
  }
  uint8_t t[6];
  switch (c) {
    case 0x00:   // RESET
      file_close(u); dir_close(u);
      strcpy(u->s.cwd, "/");
      u->s.cnv = 0; u->s.ff_res = 0; u->s.phase = PH_DONE; u->s.err = E_OK;
      return;
    case 0x01: u->s.cnv = 0; u->s.phase = PH_DONE; u->s.err = E_OK; return;
    case 0x02: u->s.cnv = 1; u->s.phase = PH_DONE; u->s.err = E_OK; return;
    case 0x04: u->s.phase = PH_DONE; u->s.err = E_OK; return;   // STORNO
    case 0x05:   // REV
      out_begin(u, true); out_bytes(u, REV_TEXT "\r", sizeof(REV_TEXT)); out_done(u);
      return;
    case 0x06: { // REVD
      uint8_t d[4] = { 0, 26, 3, u->ops->pc_type ? u->ops->pc_type() : 0 };
      out_begin(u, false); out_bytes(u, d, 4); out_done(u);
      return;
    }
    case 0x07: case 0x0B: u->s.phase = PH_DONE; u->s.err = E_OK; return;   // BOOT, GDGSYNC
    case 0x20: { // GETFREE
      uint32_t tot = 0, fr = 0;
      int r = u->ops->getfree(&tot, &fr);
      if (r) { set_res(u, r); return; }
      out_begin(u, false); out_dword(u, tot); out_dword(u, fr); out_done(u);
      return;
    }
    case 0x22: { // GETCWD "0:/..."
      out_begin(u, true);
      out_bytes(u, "0:", 2); out_bytes(u, u->s.cwd, (unsigned) strlen(u->s.cwd)); out_bytes(u, "\r", 1);
      out_done(u);
      return;
    }
    case 0x43:   // NEXT
      if (!u->s.dir_open) { u->s.phase = PH_DONE; return; }
      dir_load(u);
      u->s.phase = PH_DONE; u->s.err = E_OK;
      return;
    case 0x52: case 0x53:   // TRUNC, SYNC
      if (!u->s.file_open) { u->s.phase = PH_DONE; return; }
      if (c == 0x52) { int r = u->ops->sync(); if (!r) r = u->ops->trunc(); set_res(u, r); }
      else set_res(u, u->ops->sync());
      return;
    case 0x54:   // CLOSE (and the directory)
      file_close(u); dir_close(u);
      u->s.phase = PH_DONE; u->s.err = E_OK;
      return;
    case 0x55: case 0x56:   // TELL, SIZE
      if (!u->s.file_open) { u->s.phase = PH_DONE; return; }
      out_begin(u, false); out_dword(u, c == 0x55 ? u->ops->tell() : u->ops->size()); out_done(u);
      return;
    case 0x62: case 0x63:   // RTCGETD, RTCGETT
      if (u->ops->rtc_get) u->ops->rtc_get(t); else memset(t, 0, sizeof(t));
      out_begin(u, false); out_bytes(u, t + (c == 0x62 ? 0 : 3), 3); out_done(u);
      return;
    default:
      if (c >= 0x80 && c <= 0x89) { u->s.phase = PH_DONE; u->s.err = E_OK; return; }   // uc3 TCP / DNS: ignored
      u->s.phase = PH_DONE;   // unknown: ERROR
      return;
  }
}

// a parameter byte
static void param(uc_t *u, uint8_t v) {
  char f = u->s.fmt[u->s.fmt_i];
  if (f == 'B') {
    u->s.par[u->s.plen++] = v;
    u->s.fmt_i++;
    if (--u->s.pfree == 0 && u->s.fmt[u->s.fmt_i]) { u->s.phase = PH_DONE; u->s.err = E_ERR; return; }
  } else {
    if (u->s.cnv) v = uc_sharp_to_ascii(v);
    if (v < 0x20) {
      u->s.par[u->s.plen++] = 0;
      u->s.fmt_i++;
    } else {
      u->s.par[u->s.plen++] = v;
      if (--u->s.pfree == 0) { u->s.phase = PH_DONE; u->s.err = E_ERR; return; }
      u->s.err = E_OK;
      return;
    }
  }
  if (u->s.fmt[u->s.fmt_i]) { u->s.err = E_OK; return; }
  run(u);
}

// ---------------------------------------------------------------- ports

void uc_init(uc_t *u, const uc_ops_t *ops) {
  memset(u, 0, sizeof(*u));
  u->ops = ops;
  strcpy(u->s.cwd, "/");
  u->snap = u->s;
}

void uc_out(uc_t *u, uint8_t port, uint8_t v) {
  u->s.sts_pos = 0;
  if (port == 0) { command(u, v); return; }
  u->s.err = E_ERR;
  if (u->s.phase == PH_PARAM) { param(u, v); return; }
  if (u->s.file_open && (u->s.file_mode & FA_WRITE_)) {
    unsigned put = 0;
    u->s.cmd = 0xF1;
    int r = u->ops->write(&v, 1, &put);
    if (!r && put != 1) r = FR_DISK_ERR_;
    if (r) u->s.ff_res = (uint8_t) r; else u->s.err = E_OK;
  }
}

uint8_t uc_status(const uc_t *u, int i) {
  const uc_state_t *s = &u->s;
  switch (i) {
    case 0: {
      uint8_t v = 0;
      if (s->phase == PH_PARAM) v |= ST_BUSY;
      if (s->phase == PH_OUT) v |= ST_OUT;
      if (s->dir_open) v |= ST_DIR;
      if (s->file_open && (s->file_mode & FA_READ_)) v |= ST_RFILE;
      if (s->file_open && (s->file_mode & FA_WRITE_)) v |= ST_WFILE;
      if (s->file_open && s->eof) v |= ST_EOF;
      if (s->err) v |= ST_ERR;
      return v;
    }
    case 1: return s->cmd;
    case 2:
      if (s->err) return 0;
      if (s->phase == PH_PARAM) return s->pfree;
      if (s->phase == PH_OUT) return (uint8_t)(s->out_n - s->out_i);
      if (s->dir_open) return (uint8_t)(s->ent_n - s->ent_i);
      return 0;
    case 3: return s->ff_res;
    default: return 0;
  }
}

uint8_t uc_in(uc_t *u, uint8_t port) {
  if (port == 0) {
    if (u->s.sts_pos >= 4) return 0;
    return uc_status(u, u->s.sts_pos++);
  }
  u->s.sts_pos = 0;
  u->s.err = E_ERR;
  if (u->s.phase == PH_OUT) {
    uint8_t v = u->s.out[u->s.out_i++];
    if (u->s.out_text && u->s.cnv) v = uc_ascii_to_sharp(v);
    if (u->s.out_i >= u->s.out_n) u->s.phase = PH_DONE;
    u->s.err = E_OK;
    return v;
  }
  if (u->s.dir_open) {
    uint8_t v = u->s.ent_i < u->s.ent_n ? u->s.ent[u->s.ent_i++] : 0;
    if (u->s.dir_text && u->s.cnv) v = uc_ascii_to_sharp(v);
    u->s.err = E_OK;
    if (u->s.ent_i >= u->s.ent_n) dir_load(u);
    return v;
  }
  if (u->s.file_open) {
    uint8_t v = 0;
    unsigned got = 0;
    u->s.cmd = 0xF0;
    int r = u->ops->read(&v, 1, &got);
    if (r) { u->s.ff_res = (uint8_t) r; return 0; }
    u->s.err = E_OK;
    if (!got) { u->s.eof = true; return 0; }
    return (u->s.file_mode & FA_CNV) ? uc_ascii_to_sharp(v) : v;
  }
  return 0;
}

// ---------------------------------------------------------------- the prefetch (XFER)

static void snapshot(uc_t *u) {
  u->snap = u->s;
  u->snap_pos = u->s.file_open ? u->ops->tell() : 0;
}

// back to the snapshot: the file position, the directory reopened at its raw entry
static void restore(uc_t *u) {
  bool dir_was = u->s.dir_open;
  u->s = u->snap;
  if (u->s.file_open) u->ops->seek(u->snap_pos);
  if (u->s.dir_open) {
    if (dir_was) u->ops->closedir();
    if (u->ops->opendir(u->s.dir_path) != 0) { u->s.dir_open = false; return; }
    uc_entry_t e;
    for (uint32_t i = 0; i < u->s.dir_raw; i++) if (u->ops->readdir(&e) != 0) break;
  } else if (dir_was) {
    u->ops->closedir();
  }
}

uint16_t uc_xfer(uc_t *u, const uint8_t *req, uint16_t len, uint8_t *resp, uint16_t max) {
  uint16_t consumed = len >= 2 ? (uint16_t)(req[0] | (req[1] << 8)) : 0;
  // the state after the reads the CPU really made
  restore(u);
  for (uint16_t i = 0; i < consumed; i++) uc_in(u, 1);
  for (uint16_t i = 2; i + 1 < len; i += 2) uc_out(u, req[i], req[i + 1]);
  // what a status read gives now (the pointer starts at 0 after any 51 access or write)
  for (int i = 0; i < 4; i++) resp[i] = uc_status(u, i);
  snapshot(u);
  // prefetch what port 51 gives next; a whole buffer only when there is a stream
  unsigned n = 1;
  if (u->s.phase == PH_OUT || u->s.dir_open || u->s.file_open) n = DATA_MAX;
  if (n > (unsigned)(max - 4)) n = max - 4;
  for (unsigned i = 0; i < n; i++) resp[4 + i] = uc_in(u, 1);
  return (uint16_t)(4 + n);
}
