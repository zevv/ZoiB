/* Musical time — one list of live, instance-owned Transport publishers. */

#include "zoia.h"
#include "zbase_private.h"

struct ztime_registry {
    uint32_t version;
    uint32_t size;

    struct ztime_block stamp;    /* firmware block stamp */
    struct ztime_block block;    /* serial assigned by the time service */
    uint32_t half;               /* DMA half at the last stamp */
    uint32_t continuous;

    struct ztime_publisher *head;
    uint32_t last_owner;         /* never reused, even at the same address */
};

static struct ztime_registry *registry = 0;

unsigned zbase_time_size(void)
{
    return sizeof(struct ztime_registry);
}

static int compatible(const struct ztime_registry *r)
{
    return r && r->version == ZTIME_VERSION && r->size == sizeof *r;
}

zoib_result zbase_time_bind(struct ztime_registry *r)
{
    if (!r) {
        return ZOIB_EINVAL;
    }
    if (!compatible(r)) {
        return ZOIB_ENOTSUP;
    }
    if (registry && registry != r) {
        return ZOIB_EBUSY;
    }
    if (!registry) {
        registry = r;
    }
    return ZOIB_OK;
}

static struct ztime_registry *time_reg(void)
{
    return compatible(registry) ? registry : 0;
}


/* Block identity */

static int advance(struct ztime_block *b)
{
    if (b->lo == 0xffffffffu && b->hi == 0xffffffffu) {
        return 0; /* serial zero is invalid; never wrap to an older serial */
    }
    if (++b->lo == 0) {
        ++b->hi;
    }
    return 1;
}

struct ztime_registry ztime_storage = {
    .version = ZTIME_VERSION,
    .size = sizeof(struct ztime_registry),
};

zoib_result zbase_time_init(void)
{
    return zbase_time_bind(&ztime_storage);
}

#ifdef ZOIB_HOST
/* Explicit host block identity survives a missing/incompatible registry. */
static struct ztime_block native_block;

zoib_result zbase_time_begin_block(void)
{
    struct ztime_registry *r = time_reg();

    if (!advance(&native_block)) {
        return ZOIB_EIO;
    }
    if (r) {
        r->block = native_block;
        r->continuous = 1;
        zbase_clock_block();
    }
    return ZOIB_OK;
}
#endif

zoib_result zmod_time_enter(struct ztime_cursor *cursor, enum ztime_dispatch *dispatch)
{
    struct ztime_block stamp;

    if (!cursor || !dispatch) {
        return ZOIB_EINVAL;
    }
    *dispatch = ZTIME_SKIP;
#ifndef ZOIB_HOST
    /* 5.41 also calls process ten times on insertion outside IVG9. Test
     * context before reading the stamp or touching instance/shared state. */
    if (!(fw_ipend & (1u << 9))) {
        return ZOIB_OK;
    }

    stamp.lo = fw_dsp_block_stamp[0];
    stamp.hi = fw_dsp_block_stamp[1];
#else
    stamp = native_block;
    if (!(stamp.lo | stamp.hi)) {
        return ZOIB_OK;
    }
#endif

    if (cursor->seen && ztime_equal(stamp, cursor->stamp)) {
        return ZOIB_OK;
    }
    cursor->stamp = stamp;
    cursor->seen = 1;

    struct ztime_registry *r = time_reg();
    if (!r) {
        return ZOIB_EIO;
    }

#ifndef ZOIB_HOST
    int observed = (r->block.lo | r->block.hi) != 0;

    if (!observed || !ztime_equal(stamp, r->stamp)) {
        unsigned half = fw_dsp_dma_half;

        if (!advance(&r->block)) {
            r->continuous = 0;
            return ZOIB_EIO;
        }
        r->continuous = observed && ztime_continuous(stamp, r->stamp, half, r->half);
        r->stamp = stamp;
        r->half = half;
        zbase_clock_block();
    }
#endif

    *dispatch = ZTIME_READY;
    return ZOIB_OK;
}


ztime_block zbase_time_block(bool previous)
{
    const auto *r = time_reg();
    if (!r || (previous && !r->continuous)) return {};
    return previous ? ztime_prev(r->block) : r->block;
}

/* Publisher ownership */

static inline void set_link(struct ztime_publisher **link, struct ztime_publisher *publisher)
{
    /* Only foreground code edits links. On single-core Blackfin the graph
     * ISR sees either list at one aligned pointer store: no IRQ mask, no
     * traversal while masked. Keep initialization before publication and
     * invalidation/free after unlink. Native graph/lifecycle is serialized. */
    __asm__ volatile("" ::: "memory");
    *(struct ztime_publisher *volatile *)link = publisher;
    __asm__ volatile("" ::: "memory");
}

zoib_result zmod_time_acquire(struct ztime_publisher *publisher, uint32_t *owner)
{
    struct ztime_registry *r = time_reg();

    if (!publisher || !owner) {
        return ZOIB_EINVAL;
    }
    if (!r) {
        return ZOIB_EIO;
    }
    if (publisher->owner) {
        return ZOIB_EBUSY;
    }
    if (r->last_owner == 0xffffffffu) {
        return ZOIB_ENOMEM; /* occupation IDs exhausted, not a publisher limit */
    }

    publisher->sample[0].block.lo = publisher->sample[0].block.hi = 0;
    publisher->sample[1].block.lo = publisher->sample[1].block.hi = 0;
    publisher->next = r->head;
    publisher->owner = ++r->last_owner;
    set_link(&r->head, publisher);
    *owner = publisher->owner;
    return ZOIB_OK;
}

zoib_result zmod_time_release(struct ztime_publisher *publisher, uint32_t owner)
{
    if (!publisher || !owner) {
        return ZOIB_EINVAL;
    }
    /* Unlink even if the registry header no longer passes validation. A
     * reporting or dispatch failure must not leave a node pointing at freed
     * instance state. The bound storage and its links are still owned here. */
    if (!registry) {
        return ZOIB_EIO;
    }

    struct ztime_publisher **link = &registry->head;
    while (*link && *link != publisher) {
        link = &(*link)->next;
    }
    if (!*link || publisher->owner != owner) {
        return ZOIB_ESTALE;
    }
    set_link(link, publisher->next);
    /* The last publisher may be the last graph client: no future block
     * is guaranteed to stop its external sequencer or restore thru. */
    zbase_clock_release(owner);
    publisher->owner = 0;
    publisher->next = 0;
    return ZOIB_OK;
}


/* Publish this block, read the previous one */

/* No implicit runtime copy calls in the DSP path. */
static inline void copy_position(struct ztime_position *to, const struct ztime_position *from)
{
    to->quarter = from->quarter;
    to->quarter_tick = from->quarter_tick;
    to->bar = from->bar;
    to->bar_tick = from->bar_tick;
    to->numerator = from->numerator;
    to->denom_shift = from->denom_shift;
    to->bpm = from->bpm;
    to->running = from->running;
    to->reset = from->reset;
}

zoib_result zmod_time_publish(struct ztime_publisher *publisher, uint32_t owner,
                              unsigned id, const struct ztime_position *position)
{
    struct ztime_registry *r = time_reg();

    if (!publisher || !owner || id >= ZTIME_IDS || !position) {
        return ZOIB_EINVAL;
    }
    if (!r) {
        return ZOIB_EIO;
    }
    if (publisher->owner != owner) {
        return ZOIB_ESTALE;
    }
    if (!(r->block.lo | r->block.hi)) {
        return ZOIB_EBUSY;
    }

    struct ztime_publication *dest = &publisher->sample[r->block.lo & 1u];
    if (ztime_equal(dest->block, r->block)) {
        return ZOIB_EBUSY;
    }

    copy_position(&dest->position, position);
    dest->id = id;
    dest->block = r->block;
    return ZOIB_OK;
}

zoib_result zmod_time_read(unsigned id, enum ztime_status *status, struct ztime_sample *sample)
{
    struct ztime_registry *r = time_reg();
    const struct ztime_publisher *match = 0;

    if (id >= ZTIME_IDS || !status) {
        return ZOIB_EINVAL;
    }
    if (!r) {
        return ZOIB_EIO;
    }
    *status = ZTIME_NONE;
    if (!r->continuous || !(r->block.lo | r->block.hi)) {
        return ZOIB_OK;
    }

    struct ztime_block prev = ztime_prev(r->block);
    if (!(prev.lo | prev.hi)) {
        return ZOIB_OK;
    }

    unsigned half = prev.lo & 1u;
    for (const struct ztime_publisher *p = r->head; p; p = p->next) {
        const struct ztime_publication *src = &p->sample[half];

        if (!ztime_equal(src->block, prev) || src->id != id) {
            continue;
        }
        if (match) {
            *status = ZTIME_CONFLICT;
            return ZOIB_OK;
        }
        match = p;
    }

    if (match) {
        *status = ZTIME_MATCH;
        if (sample) {
            copy_position(&sample->position, &match->sample[half].position);
            sample->block = prev;
            sample->owner = match->owner;
        }
    }
    return ZOIB_OK;
}
