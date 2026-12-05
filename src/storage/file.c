#include "config.h"
#include "types.h"
#include "storage/file.h"
#include "main.h"

// the open core file (file1)

void file_seek(uint32_t pos) {
  f_lseek(&file1, pos);
}

size_t file_read_bytes(char *buf, size_t len) {
  return sd_read(&file1, buf, len);
}
