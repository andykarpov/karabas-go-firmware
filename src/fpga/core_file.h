#pragma once

// The core file (.kg, kgo2 of karabas-go-tools docs/kgo2.md): several boards, sections found
// through a table (lib/common kg2_format), the bitstream of link v2 (BITSTREAM_LINK2); the file
// is only read.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "types.h"
#include "kg2_format.h"
#include "ff.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KG2_EXT ".kg"
#define FILENAME_BOOT "boot" KG2_EXT

typedef struct {
  uint32_t bitstream_ofs, bitstream_len;
  uint32_t roms_ofs, roms_len;
  kg2_layout_t kg2;         // the sections of this board
} core_file_t;

// a core file by its name (.kg)
bool core_file_is_core(const char *name);
// the sections of this board of the open file f; false if it is not a core file of this board
// (a .kg without its link v2 bitstream, a broken one)
bool core_file_open(FIL *f, core_file_t *cf);
// the fields of the core list: id, name, build, visible, order, type (filename is left alone)
void core_file_info(FIL *f, const core_file_t *cf, core_list_item_t *out);
// the string ref of the STRINGS section, up to size - 1 chars ("" if out of the section)
void core_file_str(FIL *f, const core_file_t *cf, uint16_t ref, char *out, size_t size);
// len bytes at ofs of a section of this board; false if it has none or they are out of it
bool core_file_sec_read(FIL *f, const core_file_t *cf, int type, uint32_t ofs, void *buf, size_t len);

#ifdef __cplusplus
}
#endif
