/* Shared musical time service behind the bootstrap. Patch IDs A..P are
 * independent of private master occupations. Readers get copies, not pointers. */
#ifndef ZTIME_H
#define ZTIME_H
#include "ztypes.h"
#include "zoib_result.h"

#define ZTIME_QUARTER 45000u /* 60 s/min x 750 blocks/s; one tick/block per BPM */
#define ZTIME_IDS 16u
/* Two advances must fit inside the shortest Sync LFO cycle (1/64 quarter). */
#define ZTIME_MAX_STEP 350u

#define ZTIME_TRANSPORT_OPTION \
    { .name = "transport", \
      .help = "Named Transport A to P. Use the same ID on master and readers; one master per ID.", \
      ZMOD_VALUES(0, "A", "B", "C", "D", "E", "F", "G", "H", \
                            "I", "J", "K", "L", "M", "N", "O", "P") }
#define ZTIME_ID(value) ((value) & (ZTIME_IDS - 1u))

/* Raw saved function ids (opt[7]), not slots in the time registry. */
constexpr int ZTIME_TRANSPORT_FID = 3, ZTIME_SYNC_LFO_FID = 4, ZTIME_SYNC_GATE_FID = 16;

struct ztime_block { uint32_t lo, hi; };
struct ztime_position {
    uint32_t quarter, quarter_tick;
    uint32_t bar, bar_tick;          /* bar start = quarter position - bar_tick */
    uint32_t numerator, denom_shift; /* denominator = 1 << denom_shift */
    uint32_t bpm, running, reset;
};
struct ztime_sample {
    struct ztime_block block;       /* observed serial, not musical position */
    uint32_t owner;                 /* private incarnation for edge continuity */
    struct ztime_position position;
};
/* One port-wide recovered playhead. Read after time_enter; all readers
 * get the same position for a block. BPM is zero until two clocks arrive.
 * A new epoch denotes Start or SPP, not ordinary resume or clock loss. */
struct zclock_sample {
    uint32_t quarter, tick, bpm, running, epoch;
};
zoib_result zmod_clock_read(struct zclock_sample *sample);
/* After publishing, nominate this occupation for the single MIDI port.
 * The result describes the preceding block: ECONFLICT for competing
 * masters, EBUSY for TX congestion, ELIMIT for an unrepresentable SPP.
 * None of these invalidate the named timeline. */
zoib_result zmod_clock_master(unsigned id, uint32_t owner);

struct ztime_cursor {
    struct ztime_block stamp;
    uint32_t seen;
};

static inline int ztime_equal(struct ztime_block a, struct ztime_block b)
{
    return a.lo == b.lo && a.hi == b.hi;
}

/* Short intervals between cursor stamps, rounded to audio blocks. Not for
 * publication serials. 5.41 stamps count 393.216 MHz cycles (2^19/block);
 * native stamps already count blocks. Reject gaps beyond one low word. */
static inline unsigned ztime_interval(struct ztime_block now, struct ztime_block prev)
{
    if (now.hi < prev.hi || now.hi - prev.hi != (unsigned)(now.lo < prev.lo))
        return 0;
    unsigned delta = now.lo - prev.lo;
#ifdef ZOIB_HOST
    return delta;
#else
    return (delta >> 19) + ((delta >> 18) & 1u);
#endif
}

static inline struct ztime_block ztime_prev(struct ztime_block b)
{
    b.hi -= b.lo == 0;
    --b.lo;
    return b;
}

static inline unsigned ztime_bar_width(unsigned n, unsigned shift)
{
    return (4u * ZTIME_QUARTER * n) >> shift;
}

/* Embedded in Transport state; only the service may modify these fields. */
struct ztime_publication {
    struct ztime_block block;
    struct ztime_position position;
    uint32_t id;
};
struct ztime_publisher {
    struct ztime_publisher *next;
    uint32_t owner;
    struct ztime_publication sample[2]; /* indexed by block serial parity */
};

/* Foreground init/free only. Acquire with zero-initialized storage, keep it
 * at a fixed address until release, and retain the returned nonzero owner.
 * Out parameters are only valid on success. */
zoib_result zmod_time_acquire(struct ztime_publisher *publisher, uint32_t *owner);
zoib_result zmod_time_release(struct ztime_publisher *publisher, uint32_t owner);

/* Process only. Call enter first with a zero-initialized cursor. SKIP is
 * warmup/no native block or duplicate; neither state nor output may change.
 * On error consumers go quiet. Publish requires live instance storage. */
enum ztime_dispatch { ZTIME_SKIP, ZTIME_READY };
zoib_result zmod_time_enter(struct ztime_cursor *cursor, enum ztime_dispatch *dispatch);
zoib_result zmod_time_publish(struct ztime_publisher *publisher, uint32_t owner,
                              unsigned id, const struct ztime_position *position);
/* Exact preceding-block claim set, ignoring freed occupations; current
 * publications cannot change it. Pass null for sample to check status alone. */
enum ztime_status { ZTIME_NONE, ZTIME_MATCH, ZTIME_CONFLICT };
zoib_result zmod_time_read(unsigned id, enum ztime_status *status, struct ztime_sample *sample);

#endif
