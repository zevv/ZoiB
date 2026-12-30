/* Sync Gate: sample a level on the grid, or schedule a single timed gate. */
#include "zgate.h"
#include "ztime_grid.h"

enum { TRANSPORT, QUANTIZE, DURATION_NOTE, DURATION_COUNT };
enum { REQUEST, GATE, START, END };
enum { IMMEDIATE = ZTIME_32ND + 1 };
static constexpr uint8_t counts[] = {0, 1, 2, 3, 4, 6, 8, 12, 16, 32};

/* DEC-010 events, in priority order. */
enum gate_event : uint8_t { LOST = 1, RESET = 2, STOP = 4, DONE = 8, EDGE = 16, TICK = 32 };
enum gate_state : uint8_t { IDLE, ARMED, ACTIVE };
struct sync_gate {
    ztime_track track;
    zgate_trigger request;
    gate_state state;
    uint8_t quantize, note, count;
    uint32_t origin, length;
};

static int request_turn(zjack_t *jack, int detents, int push)
{
    auto *s = (sync_gate *)jack->inst->state;
    if (!jack->inst->opt[DURATION_COUNT]) return zgate_toggle_turn(jack, detents, push);
    return !s || zgate_trigger_turn(&s->request, detents, push);
}

static void gate_init(zinst_t *inst, const uint8_t *)
{
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(sync_gate));
    zmod_jack_at(inst, REQUEST)->turn = request_turn;
}

/* The only place that changes state. A falling transition consumes the
 * block; otherwise EDGE and TICK both apply, in that order. Level mode
 * has no EDGE and never arms. */
static gate_state next_state(gate_state state, unsigned events, bool level, bool high)
{
    switch (state) {
    case IDLE:
        if (level) return events & TICK && high ? ACTIVE : IDLE;
        if (!(events & EDGE)) return IDLE;
        return events & TICK ? ACTIVE : ARMED;
    case ARMED:
        if (events & (LOST | EDGE)) return IDLE;
        return events & TICK ? ACTIVE : ARMED; /* survives RESET and STOP */
    case ACTIVE:
        if (events & (LOST | RESET | STOP | DONE)) return IDLE;
        return level && events & TICK && !high ? IDLE : ACTIVE;
    }
    return IDLE;
}

/* Downbeat-to-downbeat gates count bars and follow meter changes. Other
 * starts get full relative units, never a partial first bar. Unsigned
 * elapsed ticks work across wrap: even 32 bars of 8/2 are only 23,040,000
 * ticks. */
static bool bar_gate(const sync_gate &s)
{
    return s.quantize == ZTIME_BAR && s.note == ZTIME_BAR;
}

static uint32_t gate_now(const sync_gate &s, const ztime_position &p)
{
    return bar_gate(s) ? p.bar : p.quarter * ZTIME_QUARTER + p.quarter_tick;
}

static void gate_process(zinst_t *inst)
{
    auto *s = (sync_gate *)inst->state;
    if (!s) return;
    ztime_dispatch dispatch;
    zoib_result rv = zmod_time_enter(&s->track.cursor, &dispatch);
    if (rv == ZOIB_OK && dispatch == ZTIME_SKIP) return;

    unsigned id = ZTIME_ID(inst->opt[TRANSPORT]);
    unsigned quantize = inst->opt[QUANTIZE], note = inst->opt[DURATION_NOTE];
    unsigned count = counts[inst->opt[DURATION_COUNT]];
    ztime_sample sample;
    const ztime_position &p = sample.position;
    auto grid = ztime_grid_read(&s->track, id, rv, quantize == IMMEDIATE ? (unsigned)ZTIME_4TH : quantize,
                                1, 1, sample);
    bool high = zgate_high(inst, REQUEST);
    bool edge = zgate_trigger_read(&s->request, high);
    bool changed = s->quantize != quantize || s->count != count || (count && s->note != note);
    s->quantize = quantize;
    s->note = note;
    s->count = count;

    unsigned events = count && edge ? EDGE : 0;
    uint32_t now = 0;
    if (grid.status != ZTIME_MATCH || grid.lost || changed) {
        events |= LOST;
    } else {
        now = gate_now(*s, p);
        events |= grid.reset ? RESET : 0;
        events |= !p.running ? STOP : quantize == IMMEDIATE || grid.fire ? TICK : 0;
        events |= count && s->state == ACTIVE && now - s->origin >= s->length ? DONE : 0;
    }

    gate_state previous = s->state;
    s->state = next_state(previous, events, !count, high);
    bool active = s->state == ACTIVE, started = active && previous != ACTIVE;
    if (started && count) {
        /* Subtract crossing overshoot so the end lands on the actual grid,
         * not one block late when the period is a fractional block count. */
        bool bars = bar_gate(*s);
        s->origin = now - (bars || quantize == IMMEDIATE ? 0 : grid.tick);
        s->length = count * (bars ? 1u : ztime_note_position(&p, note, 1).width);
    }
    zmod_cv_out(inst, GATE, active ? 0x7fffffff : 0);
    zmod_cv_out(inst, START, started ? 0x7fffffff : 0);
    zmod_cv_out(inst, END, !active && previous == ACTIVE ? 0x7fffffff : 0);
}

static constexpr zmod_opt options[] = {
    [TRANSPORT] = ZTIME_TRANSPORT_OPTION,
    [QUANTIZE] = { .name = "quantize", .help = "", ZMOD_VALUES(ZTIME_4TH, ZTIME_NOTES, "immediate") },
    [DURATION_NOTE] = { .name = "duration note", .help = "", ZMOD_VALUES(ZTIME_4TH, ZTIME_NOTES) },
    [DURATION_COUNT] = { .name = "duration count", .help = "",
        ZMOD_VALUES(0, "unlimited", "1", "2", "3", "4", "6", "8", "12", "16", "32") },
};
static_assert(options[DURATION_COUNT].nvalues == sizeof counts / sizeof *counts);

static constexpr zmod_jackdef jacks[] = {
    [REQUEST] = ZMOD_CV_IN(.name = "request", .help = ""),
    [GATE] = ZMOD_CV_OUT(.name = "gate", .help = ""),
    [START] = ZMOD_CV_OUT(.name = "start", .help = ""),
    [END] = ZMOD_CV_OUT(.name = "end", .help = ""),
};

static constexpr zmod_spec syncgate = {
    .fid = ZTIME_SYNC_GATE_FID,
    .quality = ZOIB_UGLY,
    .name = "Sync Gate",
    .category = ZMOD_CV,
    .help = "",
    .options = options,
    .jacks = jacks,
    .metrics = {},
    .callbacks = { .init = gate_init, .process = gate_process },
};

ZMOD_REGISTER(syncgate);
