#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "kg_update.h"

bool kg_update_core_name_ok(const char *name) {
  size_t len = strlen(name);
  if (len < 4 || len > 32 || strcasecmp(name + len - 3, ".kg") != 0) return false;
  if (name[0] == '.' || name[len - 4] == ' ') return false;
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char) name[i];
    if (c < 0x20 || c > 0x7E || strchr("/\\:*?\"<>|", c)) return false;
  }
  return true;
}

bool kg_update_backup_name_ok(const char *name) {
  static const char pattern[] = "backup_dddd-dd-dd_dd-dd-dd";
  if (strlen(name) != sizeof(pattern) - 1) return false;
  for (size_t i = 0; pattern[i]; i++) {
    if (pattern[i] == 'd' ? (name[i] < '0' || name[i] > '9') : name[i] != pattern[i]) return false;
  }
  return true;
}

int kg_update_backup_json(char *out, size_t max, const char *folder, const char *firmware, int board,
                          const char *const *cores, int count) {
  if (!kg_update_backup_name_ok(folder)) return -1;
  const char *d = folder + 7; // YYYY-MM-DD_HH-MM-SS
  size_t n = 0;
  int w = snprintf(out, max,
                   "{\n  \"schema\": 1,\n  \"created\": \"%.10sT%.2s:%.2s:%.2s\",\n  \"firmware\": \"%s\",\n"
                   "  \"firmwareFile\": \"\",\n  \"board\": %d,\n  \"modelIndex\": %d,\n  \"cores\": [",
                   d, d + 11, d + 14, d + 17, firmware, board, board - 1);
  if (w < 0 || (size_t) w >= max) return -1;
  n = (size_t) w;
  for (int i = 0; i < count; i++) {
    if (!kg_update_core_name_ok(cores[i])) return -1; // no quote or backslash to escape then
    w = snprintf(out + n, max - n, "%s\n    \"%s\"", i ? "," : "", cores[i]);
    if (w < 0 || (size_t) w >= max - n) return -1;
    n += (size_t) w;
  }
  w = snprintf(out + n, max - n, "%s]\n}\n", count ? "\n  " : "");
  if (w < 0 || (size_t) w >= max - n) return -1;
  return (int) (n + (size_t) w);
}
