#pragma once
#include "zstub.h"
#define LED_BTCONNECTED (1 << 2)
#define LED_BTSCANNING (1 << 3)
extern uint32_t test_ledflags;
static inline void setLEDFlag(uint32_t f) { test_ledflags |= f; }
static inline void clearLEDFlag(uint32_t f) { test_ledflags &= ~f; }
