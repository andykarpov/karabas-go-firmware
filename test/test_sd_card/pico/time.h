#pragma once
// a stand-in: the time goes on with every look
#include <stdint.h>
static inline uint32_t time_us_32(void) { static uint32_t t; return t += 50; }
