// Wing Hand hub: crash record kept across the reset done by the hub's crash handler (hub_fatal.c)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct HubCrashRecord {
  uint32_t magic, count, reason, pc, lr, thread, check;
};
#define HUB_CRASH_MAGIC 0x48554221u

extern struct HubCrashRecord hub_crashrec;  // In RAM that is not cleared at boot
uint32_t hubCrashCheck(const struct HubCrashRecord *r);

#ifdef __cplusplus
}
#endif
