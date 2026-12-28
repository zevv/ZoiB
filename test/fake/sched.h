/* Fake SCHED v1 with one armed item. fake_sched_run dispatches it. */
#ifndef TEST_FAKE_SCHED_H
#define TEST_FAKE_SCHED_H
#include <string.h>
#include "zsched.h"

static struct {
    uint64_t now;
    struct zsched_work *armed;
    int arms, cancels;
    int fail_at;                /* this arm (1-based) returns ZOIB_EGUARD; 0: none */
} fake_sched;

static uint64_t fake_sched_now(void) { return fake_sched.now; }

static zoib_result fake_sched_arm_at(struct zsched_work *item, uint64_t deadline)
{
    (void)deadline;
    if (!item || !item->run) return ZOIB_EINVAL;
    if (++fake_sched.arms == fake_sched.fail_at) return ZOIB_EGUARD;
    fake_sched.armed = item;
    return ZOIB_OK;
}

static zoib_result fake_sched_cancel(struct zsched_work *item)
{
    if (!item) return ZOIB_EINVAL;
    ++fake_sched.cancels;
    if (fake_sched.armed == item) fake_sched.armed = 0;
    return ZOIB_OK;
}

static const struct zoib_SCHED_v1 fake_sched_api = {
    .now = fake_sched_now, .arm_at = fake_sched_arm_at, .cancel = fake_sched_cancel,
};

/* Run the armed item once. Returns 0 if none was armed. */
static int fake_sched_run(void)
{
    struct zsched_work *item = fake_sched.armed;
    if (!item) return 0;
    fake_sched.armed = 0;
    item->run(item);
    return 1;
}

/* Run until no item is armed, at most limit dispatches. */
static int fake_sched_drain(int limit)
{
    int n = 0;
    while (n < limit && fake_sched_run()) ++n;
    return n;
}

/* Time zero, nothing armed, every arm succeeds. */
static void fake_sched_reset(void)
{
    memset(&fake_sched, 0, sizeof fake_sched);
}

#endif
