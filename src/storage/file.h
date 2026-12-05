#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "config.h"
#include "types.h"
#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

// the open core file (file1)
void file_seek(uint32_t pos);
size_t file_read_bytes(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
