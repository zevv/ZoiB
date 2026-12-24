#ifndef ZSCHED_H
#define ZSCHED_H

#include "zoia.h"
#include "zoib_result.h"

/* At the expected 393.216 MHz core clock. */
#define ZSCHED_TICKS_PER_MS 3u

static inline uint64_t zsched_ms(uint32_t ms)
{
    /* Keep both products 32-bit so Blackfin packages need no __muldi3. */
    const uint32_t lo = (ms & 0xffffu) * ZSCHED_TICKS_PER_MS;
    const uint32_t hi = (ms >> 16) * ZSCHED_TICKS_PER_MS;
    return ((uint64_t)hi << 16) + lo;
}

/* Caller-owned, one-shot foreground work. Initialize with { .run = cb }.
 * Only the scheduler may modify next, link, and deadline. Keep an armed item
 * (including its callback) stable at its address; cancel before releasing it.
 * The scheduler unlinks it before calling run and does not touch it afterward:
 * the callback may rearm it, change other work, or release its own storage. */
struct zsched_work {
    void (*run)(struct zsched_work *item);
    struct zsched_work *next;
    struct zsched_work **link;
    uint64_t deadline;
};

/* Foreground only, never from an IRQ. Callbacks must return promptly and must
 * not wait for other foreground work. Ticks are absolute and monotonic; there
 * is no hard real-time guarantee. A hookless initializer may return arm_at's
 * result as its last activation step; hook owners must wait until active.
 * Cancel package work on retirement and instance work before destruction. */
struct zoib_SCHED_v1 {
    uint64_t (*now)(void);
    /* Replace any existing deadline. A pass samples time once, then runs
     * eligible items earliest first, FIFO by arm for ties. Even a past
     * deadline is eligible only starting with the next pass.
     * Returns ZOIB_EINVAL for a null item or callback. A valid arm enables
     * dispatch until reboot if it is not already enabled. Refusal
     * (ZOIB_EGUARD on a stock poll mismatch) leaves the item and queue unchanged
     * and can be retried. */
    zoib_result (*arm_at)(struct zsched_work *item, uint64_t deadline);
    /* Removes even work already due in this pass. Idle is a successful no-op;
     * a null item returns ZOIB_EINVAL. */
    zoib_result (*cancel)(struct zsched_work *item);
};

#endif
