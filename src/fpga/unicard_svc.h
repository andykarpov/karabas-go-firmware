#pragma once
#include <stdint.h>

// RPC service 4 UNICARD (the sharpmz core): XFER, see unicard_svc.c
void unicard_svc_reset(void);   // another core: the file / directory of the Unicard closed
uint16_t unicard_svc_xfer(const uint8_t *req, uint16_t len, uint8_t *out, uint16_t max);
