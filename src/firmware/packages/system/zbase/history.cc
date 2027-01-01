/* Live writers own the list nodes, sample rings and both cursor snapshots. */
#include "zbase_private.h"
#include "zhistory.h"

static zhistory_writer *writers;
static unsigned last_owner;

/* Foreground edits, single-core graph ISR readers. Publish a fully built
 * node in one aligned store; unlink before the vendor frees its state. */
static void link_writer(zhistory_writer **link, zhistory_writer *w)
{
    __asm__ volatile("" ::: "memory");
    *(zhistory_writer *volatile *)link = w;
    __asm__ volatile("" ::: "memory");
}

zoib_result zhistory_attach(zhistory_writer *w, const int32_t *audio, unsigned capacity)
{
    if (!w || !audio || !capacity || capacity % ZOIA_BLOCK) return ZOIB_EINVAL;
    if (w->slots[0].view.owner) return ZOIB_EBUSY;
    if (last_owner == 0xffffffffu) return ZOIB_ELIMIT;
    ++last_owner;
    for (auto &slot : w->slots) {
        slot.block = {};
        slot.view.audio = audio;
        slot.view.capacity = capacity;
        slot.view.owner = last_owner;
    }
    w->next = writers;
    link_writer(&writers, w);
    return ZOIB_OK;
}

void zhistory_detach(zhistory_writer *w)
{
    for (auto **p = &writers; *p; p = &(*p)->next) {
        if (*p != w) continue;
        link_writer(p, w->next);
        w->slots[0].view.owner = 0;
        return;
    }
}

void zhistory_publish(zhistory_writer *w, unsigned id, unsigned next, unsigned valid)
{
    const auto block = zbase_time_block(false);
    auto &slot = w->slots[block.lo & 1];
    slot.id = id;
    slot.view.next = next;
    slot.view.valid = valid;
    slot.block = block;
}

const zhistory_view *zhistory_read(unsigned id)
{
    const auto prev = zbase_time_block(true);
    if (!(prev.lo | prev.hi)) return nullptr;
    const zhistory_view *match = nullptr;
    for (auto *w = writers; w; w = w->next) {
        const auto &slot = w->slots[prev.lo & 1];
        if (slot.id != id || !ztime_equal(slot.block, prev)) continue;
        if (match) return nullptr;
        match = &slot.view;
    }
    return match;
}
