// A FatFs stand-in for the host test of third_party/mist_hdd: files are byte arrays in memory
// (test_main.c), with the calls and macros hdd.c and hdd_port.h use.
#ifndef FF_DEFINED
#define FF_DEFINED

#include <stdint.h>

typedef unsigned int UINT;
typedef unsigned char BYTE;
typedef uint64_t FSIZE_t;

typedef enum {
  FR_OK = 0,
  FR_DISK_ERR,
  FR_NO_FILE = 4,
  FR_DENIED = 7,
  FR_INVALID_OBJECT = 9,
} FRESULT;

#define FA_READ 0x01
#define FA_WRITE 0x02

typedef struct {
  uint8_t *data;  // NULL: not open
  FSIZE_t size;
  FSIZE_t fptr;
  BYTE flag;
} FIL;

#define f_size(fp) ((fp)->size)
#define f_tell(fp) ((fp)->fptr)

FRESULT f_open(FIL *fp, const char *path, BYTE mode);
FRESULT f_close(FIL *fp);
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br);
FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw);
FRESULT f_lseek(FIL *fp, FSIZE_t ofs);
FRESULT f_sync(FIL *fp);

#endif
