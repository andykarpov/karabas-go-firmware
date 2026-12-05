#include <string.h>
#include "crc32.h"
#include "fw_slots.h"

static uint32_t hdr_crc(const fw_hdr_t *h) {
  return kg_crc32_final(kg_crc32_update(KG_CRC32_INIT, (const uint8_t *) h, offsetof(fw_hdr_t, hdr_crc)));
}

bool fw_boot_info_ok(const fw_boot_info_t *b) { return b->magic == FW_BOOT_MAGIC && b->layout == FW_LAYOUT; }

bool fw_hdr_ok(const fw_hdr_t *h, uint8_t hw_id) {
  return h->magic == FW_MAGIC && h->layout == FW_LAYOUT && h->link_addr == FW_LINK_ADDR &&
         h->size > 0 && h->size <= FW_SLOT_SIZE - FW_HDR_SIZE && (hw_id == 0 || h->hw_id == hw_id) &&
         h->hdr_crc == hdr_crc(h);
}

void fw_hdr_make(fw_hdr_t *h, uint8_t hw_id, const char *version, const uint8_t *prog, uint32_t size) {
  memset(h, 0, sizeof(*h));
  h->magic = FW_MAGIC;
  h->layout = FW_LAYOUT;
  h->hw_id = hw_id;
  h->link_addr = FW_LINK_ADDR;
  h->size = size;
  h->crc = kg_crc32_final(kg_crc32_update(KG_CRC32_INIT, prog, size));
  strncpy(h->version, version, sizeof(h->version) - 1);
  h->hdr_crc = hdr_crc(h);
}

uint32_t fw_slot_crc(const fw_flash_ops_t *f, uint32_t slot, uint32_t size) {
  uint32_t crc = KG_CRC32_INIT;
  for (uint32_t at = 0; at < size; at += FW_SECTOR) {
    uint32_t n = size - at < FW_SECTOR ? size - at : FW_SECTOR;
    crc = kg_crc32_update(crc, f->read(slot + FW_HDR_SIZE + at), n);
  }
  return kg_crc32_final(crc);
}

static void read_hdr(const fw_flash_ops_t *f, uint32_t slot, fw_hdr_t *h) { memcpy(h, f->read(slot), sizeof(*h)); }

// len bytes of f->buf from..len programmed at ofs (a sector start), the last page filled with 0xFF
static void program_sector(const fw_flash_ops_t *f, uint32_t ofs, uint32_t from, uint32_t len) {
  uint32_t end = (len + FW_PAGE - 1) & ~(FW_PAGE - 1);
  memset(f->buf + len, 0xFF, end - len);
  f->erase(ofs, FW_SECTOR);
  if (end > from) f->program(ofs + from, f->buf + from, end - from);
}

// the header page of a slot written from h (the rest of the page 0xFF)
static void program_hdr(const fw_flash_ops_t *f, uint32_t slot, const fw_hdr_t *h) {
  memset(f->buf, 0xFF, FW_PAGE);
  memcpy(f->buf, h, sizeof(*h));
  f->program(slot, f->buf, FW_PAGE);
}

// B into A, A's header page last; true: A checked
static bool copy_b_to_a(const fw_flash_ops_t *f, const fw_hdr_t *h) {
  uint32_t total = FW_HDR_SIZE + h->size;
  for (uint32_t at = 0; at < total; at += FW_SECTOR) {
    uint32_t n = total - at < FW_SECTOR ? total - at : FW_SECTOR;
    memcpy(f->buf, f->read(FW_SLOT_B + at), n);
    program_sector(f, FW_SLOT_A + at, at == 0 ? FW_HDR_SIZE : 0, n);
  }
  if (fw_slot_crc(f, FW_SLOT_A, h->size) != h->crc) return false;
  program_hdr(f, FW_SLOT_A, h);
  fw_hdr_t a;
  read_hdr(f, FW_SLOT_A, &a);
  return memcmp(&a, h, sizeof(a)) == 0;
}

bool fw_boot(const fw_flash_ops_t *f) {
  fw_hdr_t a, b;
  read_hdr(f, FW_SLOT_B, &b);
  if (fw_hdr_ok(&b, 0)) {
    read_hdr(f, FW_SLOT_A, &a);
    // A is B already (a power cut after the copy, before B was erased): no copy again
    bool done = memcmp(&a, &b, sizeof(a)) == 0 && fw_slot_crc(f, FW_SLOT_A, a.size) == a.crc;
    bool b_good = done || fw_slot_crc(f, FW_SLOT_B, b.size) == b.crc;
    for (int tries = 0; tries < 3 && !done && b_good; tries++) done = copy_b_to_a(f, &b);
    // copied, or B is bad: B no longer waits. A copy failed three times (A has no header, the
    // bootrom's drive comes up) leaves B waiting: the next start tries again.
    if (done || !b_good) f->erase(FW_SLOT_B, FW_SECTOR);
  }
  read_hdr(f, FW_SLOT_A, &a);
  return fw_hdr_ok(&a, 0);
}

bool fw_stage_sector(const fw_flash_ops_t *f, uint32_t k, const uint8_t *data, uint32_t len) {
  if (len == 0 || len > FW_SECTOR || (k == 0 && len < FW_HDR_SIZE)) return false;
  if ((uint64_t) k * FW_SECTOR + len > FW_SLOT_SIZE) return false;
  memmove(f->buf, data, len);
  program_sector(f, FW_SLOT_B + k * FW_SECTOR, k == 0 ? FW_HDR_SIZE : 0, len);
  return true;
}

bool fw_stage_end(const fw_flash_ops_t *f, const fw_hdr_t *h, uint8_t hw_id) {
  if (!fw_hdr_ok(h, hw_id) || fw_slot_crc(f, FW_SLOT_B, h->size) != h->crc) return false;
  program_hdr(f, FW_SLOT_B, h);
  fw_hdr_t b;
  read_hdr(f, FW_SLOT_B, &b);
  return memcmp(&b, h, sizeof(b)) == 0;
}
