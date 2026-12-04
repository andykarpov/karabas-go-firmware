#pragma once
#include <stdbool.h>
#include <stddef.h>

// The checks and the backup manifest of RPC service 5 UPDATE (the core updates of the boot menu,
// docs/link_v2.md 5.9): hardware independent, tested on the host (test_kg_update).

// a core file of the card root that UPDATE may write: "<name>.kg" (any case), 4..32 bytes,
// printable ASCII without the characters FAT or a path would take: / \ : * ? " < > |, no leading
// dot, no trailing space
bool kg_update_core_name_ok(const char *name);

// a backup folder of the card root as kgff names it: "backup_YYYY-MM-DD_HH-MM-SS"
bool kg_update_backup_name_ok(const char *name);

// backup.json of a backup folder in the layout of kgff (xdemax/kgff: schema 1, created, firmware,
// firmwareFile, board, modelIndex, cores). created comes from the folder name (local time, as
// kgff's folder name; kgff writes UTC there, nothing reads it). The core names must pass
// kg_update_core_name_ok. Returns the length written to out (with a NUL), -1 if it does not fit.
int kg_update_backup_json(char *out, size_t max, const char *folder, const char *firmware, int board,
                          const char *const *cores, int count);
