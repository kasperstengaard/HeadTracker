/*
 * Wing Hand hub: crash handler (hub firmware only).
 *
 * Zephyr's default reaction to a crash is to halt the CPU. The PPM output runs from a zero-latency
 * timer interrupt, which a halt does NOT stop, so the radio would keep getting the last throttle.
 * On any crash the hub therefore resets instead: a reset stops PPM at once, then the hub boots
 * with failsafe values and reconnects the gloves. Where it crashed is kept in RAM that survives
 * the reset; btparahub.cpp shows it in the GUI log.
 * (In C: Zephyr 2.7's fatal.h has no C++ guards.)
 */
#if defined(HT_HUB)

#if __has_include(<zephyr/kernel.h>)
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/section_tags.h>
typedef struct arch_esf hub_esf_t;
#else
#include <fatal.h>
#include <linker/section_tags.h>
#include <zephyr.h>
typedef z_arch_esf_t hub_esf_t;
#endif
#include <soc.h>

#include "hub_crash.h"

__noinit struct HubCrashRecord hub_crashrec;

uint32_t hubCrashCheck(const struct HubCrashRecord *r)
{
  return r->magic ^ r->count ^ r->reason ^ r->pc ^ r->lr ^ r->thread ^ 0xA5A5A5A5u;
}

void k_sys_fatal_error_handler(unsigned int reason, const hub_esf_t *esf)
{
  uint32_t count = 0;
  if (hub_crashrec.magic == HUB_CRASH_MAGIC && hub_crashrec.check == hubCrashCheck(&hub_crashrec))
    count = hub_crashrec.count;
  hub_crashrec.magic = HUB_CRASH_MAGIC;
  hub_crashrec.count = count + 1;
  hub_crashrec.reason = reason;
  hub_crashrec.pc = esf ? esf->basic.pc : 0;
  hub_crashrec.lr = esf ? esf->basic.lr : 0;
  hub_crashrec.thread = (uint32_t)k_current_get();
  hub_crashrec.check = hubCrashCheck(&hub_crashrec);
  NVIC_SystemReset();
}

#endif
