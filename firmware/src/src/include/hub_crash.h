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
#define HUB_CRASH_REASON_CTLR_ASSERT 100u  // Bluetooth controller assert: pc = file name, lr = line

extern struct HubCrashRecord hub_crashrec;  // In RAM that is not cleared at boot
uint32_t hubCrashCheck(const struct HubCrashRecord *r);

uint32_t hubResetReason(void);  // nRF RESETREAS at boot (read once, then cleared)

#ifdef __cplusplus
}
#endif
