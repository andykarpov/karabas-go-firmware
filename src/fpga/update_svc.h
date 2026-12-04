#pragma once
#include <stdint.h>

// RPC service 5 UPDATE (the core updates of the boot menu): BEGIN, WRITE, COMMIT, ABORT, FW_BEGIN,
// FW_APPLY (the firmware), see update_svc.c
void update_svc_reset(void);   // another core: the file being written dropped
uint8_t update_svc(uint8_t fn, const uint8_t *data, uint16_t len, uint8_t *out, uint16_t *n);
void update_svc_tick(void);    // the MCU started again after FW_APPLY
