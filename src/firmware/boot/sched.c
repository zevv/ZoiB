#include "zoib_sched.h"

ZOIB_ASSERT(sizeof(uint64_t) == 8, zsched_tick_size);

/* Explicitly initialized DATA with the stage 1 build flags (no BSS). */
static struct zsched_work *pending = 0;
static int dispatching = 0;

static void unlink_work(struct zsched_work *item)
{
    if (item->link) {
        *item->link = item->next;
        if (item->next) {
            item->next->link = item->link;
        }
        item->link = 0;
        item->next = 0;
    }
}

zoib_result zoib_sched_arm_at(struct zsched_work *item, uint64_t deadline)
{
    if (!item || !item->run) {
        return ZOIB_EINVAL;
    }
    const zoib_result result = zoib_sched_enable();
    if (result != ZOIB_OK) {
        return result;
    }

    unlink_work(item);
    struct zsched_work **link = &pending;
    while (*link && (*link)->deadline <= deadline) {
        link = &(*link)->next;
    }
    item->deadline = deadline;
    item->link = link;
    item->next = *link;
    if (item->next) {
        item->next->link = &item->next;
    }
    *link = item;
    return ZOIB_OK;
}

zoib_result zoib_sched_cancel(struct zsched_work *item)
{
    if (!item) {
        return ZOIB_EINVAL;
    }
    unlink_work(item);
    return ZOIB_OK;
}

void zoib_sched_dispatch(void)
{
    if (!pending || dispatching) {
        return;
    }
    dispatching = 1;

    const uint64_t now = zoib_clock_now();
    struct zsched_work **end = &pending;
    while (*end && (*end)->deadline <= now) {
        end = &(*end)->next;
    }
    if (end != &pending) {
        /* Detach the eligible prefix before callbacks. Arms go only into
         * pending; the backlinks let either queue be canceled directly. */
        struct zsched_work *ready = pending;
        pending = *end;
        *end = 0;
        if (pending) {
            pending->link = &pending;
        }
        ready->link = &ready;
        while (ready) {
            struct zsched_work *item = ready;
            unlink_work(item);
            item->run(item);
        }
    }

    dispatching = 0;
}
