/* Platform operations shared by all packages. */

#include "stage1.h"
#include "zoib_sched.h"

static uint32_t irq_save(void)
{
    uint32_t mask;

    __asm__ volatile("cli %0;" : "=d"(mask) : : "memory");
    return mask;
}

static void irq_restore(uint32_t mask)
{
    __asm__ volatile("sti %0;" : : "d"(mask) : "memory");
}

const struct zpk_platform zoib_package_platform = {
    .adler32 = mz_adler32,
    .sync_code = zoib_sync_code,
    .irq_save = irq_save,
    .irq_restore = irq_restore,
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
}

zoib_result zoib_sched_enable(void)
{
    /* Enable is foreground-only; success lasts until reboot. Stage 1
     * stores explicit zero initializers in DATA, not BSS. */
    static int enabled = 0;
    if (enabled) {
        return ZOIB_OK;
    }

    /* Blackfin words form one trusted CALL record for the outer poll site.
     * Other callers of fw_main_poll remain untouched. */
    static const uint32_t record[] = {
        (address_t)fw_hook_main_poll, (address_t)fw_main_poll, 0, ZPK_NO_TRAMP,
    };
    static const struct zoib_hooks hook = {
        .records = (const uint8_t *)record,
        .base = (address_t)zoib_sched_poll,
        .count = 1,
    };

    const uint32_t mask = irq_save();
    const zoib_result rv = zoib_hooks_apply_locked(&hook, zoib_sync_code);
    if (rv == ZOIB_OK) {
        enabled = 1;
    }
    irq_restore(mask);
    return rv;
}
