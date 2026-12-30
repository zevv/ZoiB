/* Platform operations shared by all packages. */

#include "stage1.h"
#include "zoib_sched.h"
#include "fs.h"
#include "bfin.hh"

const struct zpk_platform zoib_package_platform = {
    .adler32 = mz_adler32,
    .sync_code = bfin::sync_code,
    .irq_save = bfin::irq_save,
    .irq_restore = [](uint32_t mask) {
        bfin::barrier(); // publish callback slots and the runtime node before unmasking
        bfin::irq_restore(mask);
    },
};

uint64_t zoib_clock_now(void)
{
    uint32_t lo, hi, mask;

    /* Reading CYCLES latches CYCLES2. Protect the pair from IRQ readers. */
    __asm__ volatile("cli %0; %1 = CYCLES; %2 = CYCLES2; sti %0;"
                     : "=&d"(mask), "=&d"(lo), "=&d"(hi) : : "memory");
    /* 3 ticks/ms at the expected CCLK of 393.216 MHz. */
    return (((uint64_t)hi << 32) | lo) >> 17;
}

void zoib_sched_poll(void)
{
    fw_main_poll();
    zoib_sched_dispatch();
    zsd_recover();
}

/* Foreground only. Each site is guarded once and stays installed until reboot. */
static zoib_result enable(int *enabled, const uint16_t *site, address_t original, address_t replacement)
{
    if (*enabled) return ZOIB_OK;
    const uint32_t record[] = { (address_t)site, original, 0, ZPK_NO_TRAMP };
    const struct zoib_hooks hook = {
        .records = (const uint8_t *)record, .base = replacement, .count = 1,
    };

    bfin::irq_guard lock;
    const zoib_result rv = zoib_hooks_apply_locked(&hook, bfin::sync_code);
    if (rv == ZOIB_OK) {
        *enabled = 1;
    }
    return rv;
}

zoib_result zoib_sched_enable(void)
{
    static int enabled = 0;
    return enable(&enabled, fw_hook_main_poll, (address_t)fw_main_poll, (address_t)zoib_sched_poll);
}

zoib_result zsd_watch(void)
{
    static int enabled = 0;
    zoib_result r = zoib_sched_enable();
    if (r != ZOIB_OK) return r;
    return enable(&enabled, fw_hook_sd_removed, (address_t)fw_sd_abort, (address_t)zsd_removed);
}
