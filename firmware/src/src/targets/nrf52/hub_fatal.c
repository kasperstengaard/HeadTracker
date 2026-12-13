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

static void recordAndReset(uint32_t reason, uint32_t pc, uint32_t lr)
{
  uint32_t count = 0;
  if (hub_crashrec.magic == HUB_CRASH_MAGIC && hub_crashrec.check == hubCrashCheck(&hub_crashrec))
    count = hub_crashrec.count;
  hub_crashrec.magic = HUB_CRASH_MAGIC;
  hub_crashrec.count = count + 1;
  hub_crashrec.reason = reason;
  hub_crashrec.pc = pc;
  hub_crashrec.lr = lr;
  hub_crashrec.thread = (uint32_t)k_current_get();
  hub_crashrec.check = hubCrashCheck(&hub_crashrec);
  NVIC_SystemReset();
}

void k_sys_fatal_error_handler(unsigned int reason, const hub_esf_t *esf)
{
  recordAndReset(reason, esf ? esf->basic.pc : 0, esf ? esf->basic.lr : 0);
}

// Bluetooth controller asserts (CONFIG_BT_CTLR_ASSERT_HANDLER in hub.conf): keep file and line
void bt_ctlr_assert_handle(char *file, uint32_t line)
{
  recordAndReset(HUB_CRASH_REASON_CTLR_ASSERT, (uint32_t)file, line);
}

// ---- Reset reason ----
uint32_t hubResetReason(void)
{
  static uint32_t reason = 0xFFFFFFFFu;
  if (reason == 0xFFFFFFFFu) {
    reason = NRF_POWER->RESETREAS;
    NRF_POWER->RESETREAS = reason;  // Write 1s to clear, so the next boot shows a fresh reason
  }
  return reason;
}

#endif
