/* Sync Gate: sample a level on the grid, or schedule a single timed gate. */
#include "zgate.h"
#include "ztime_grid.h"

namespace {
enum class Option { Transport, Quantize, DurationNote, DurationCount };
enum class Jack { Request, Gate, Start, End };
}

constexpr uint8_t IMMEDIATE = (int)Note::ThirtySecond + 1;
static constexpr uint8_t counts[] = {0, 1, 2, 3, 4, 6, 8, 12, 16, 32};

/* DEC-010 events, in priority order. */
enum class GateEvent : uint8_t {
    None = 0, Lost = 1, Reset = 2, Stop = 4, Done = 8, Edge = 16, Tick = 32
};

static constexpr GateEvent operator|(GateEvent a, GateEvent b)
{
    return (GateEvent)((int)a | (int)b);
}

enum class GateState : uint8_t { Idle, Armed, Active };
struct sync_gate {
    ztime_track track;
    zgate_trigger request;
    GateState state;
    uint8_t quantize;
    Note note;
    uint8_t count;
    uint32_t origin, length;
};

static int request_turn(zjack_t *jack, int detents, int push)
{
    auto *s = (sync_gate *)jack->inst->state;
    if (!jack->inst->opt[(int)Option::DurationCount]) return zgate_toggle_turn(jack, detents, push);
    return !s || zgate_trigger_turn(&s->request, detents, push);
}

static void gate_init(zinst_t *inst, const uint8_t *)
{
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(sync_gate));
    zmod_jack_at(inst, (int)Jack::Request)->turn = request_turn;
}

/* The only place that changes state. A falling transition consumes the
 * block; otherwise EDGE and TICK both apply, in that order. Level mode
 * has no EDGE and never arms. */
static GateState next_state(GateState state, GateEvent events, bool level, bool high)
{
    auto has = [events](GateEvent mask) { return ((int)events & (int)mask) != 0; };
    switch (state) {
    case GateState::Idle:
        if (level) return has(GateEvent::Tick) && high ? GateState::Active : GateState::Idle;
        if (!has(GateEvent::Edge)) return GateState::Idle;
        return has(GateEvent::Tick) ? GateState::Active : GateState::Armed;
    case GateState::Armed:
        if (has(GateEvent::Lost | GateEvent::Edge)) return GateState::Idle;
        return has(GateEvent::Tick) ? GateState::Active : GateState::Armed; /* survives RESET and STOP */
    case GateState::Active:
        if (has(GateEvent::Lost | GateEvent::Reset | GateEvent::Stop | GateEvent::Done))
            return GateState::Idle;
        return level && has(GateEvent::Tick) && !high ? GateState::Idle : GateState::Active;
    }
    return GateState::Idle;
}

/* Downbeat-to-downbeat gates count bars and follow meter changes. Other
 * starts get full relative units, never a partial first bar. Unsigned
 * elapsed ticks work across wrap: even 32 bars of 8/2 are only 23,040,000
 * ticks. */
static bool bar_gate(const sync_gate &s)
{
    return s.quantize == (int)Note::Bar && s.note == Note::Bar;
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

    unsigned id = ZTIME_ID(inst->opt[(int)Option::Transport]);
    unsigned quantize = inst->opt[(int)Option::Quantize];
    auto note = (Note)inst->opt[(int)Option::DurationNote];
    unsigned count = counts[inst->opt[(int)Option::DurationCount]];
    ztime_sample sample;
    const ztime_position &p = sample.position;
    auto grid = ztime_grid_read(&s->track, id, rv, quantize == IMMEDIATE ? Note::Quarter : (Note)quantize,
                                1, 1, sample);
    bool high = zgate_high(inst, (int)Jack::Request);
    bool edge = zgate_trigger_read(&s->request, high);
    bool changed = s->quantize != quantize || s->count != count || (count && s->note != note);
    s->quantize = quantize;
    s->note = note;
    s->count = count;

    GateEvent events = count && edge ? GateEvent::Edge : GateEvent::None;
    uint32_t now = 0;
    if (grid.status != ZTIME_MATCH || grid.lost || changed) {
        events = events | GateEvent::Lost;
    } else {
        now = gate_now(*s, p);
        if (grid.reset) events = events | GateEvent::Reset;
        if (!p.running) events = events | GateEvent::Stop;
        else if (quantize == IMMEDIATE || grid.fire) events = events | GateEvent::Tick;
        if (count && s->state == GateState::Active && now - s->origin >= s->length)
            events = events | GateEvent::Done;
    }

    GateState previous = s->state;
    s->state = next_state(previous, events, !count, high);
    bool active = s->state == GateState::Active, started = active && previous != GateState::Active;
    if (started && count) {
        /* Subtract crossing overshoot so the end lands on the actual grid,
         * not one block late when the period is a fractional block count. */
        bool bars = bar_gate(*s);
        s->origin = now - (bars || quantize == IMMEDIATE ? 0 : grid.tick);
        s->length = count * (bars ? 1u : ztime_note_position(&p, note, 1).width);
    }
    zmod_cv_out(inst, (int)Jack::Gate, active ? 0x7fffffff : 0);
    zmod_cv_out(inst, (int)Jack::Start, started ? 0x7fffffff : 0);
    zmod_cv_out(inst, (int)Jack::End, !active && previous == GateState::Active ? 0x7fffffff : 0);
}

static constexpr zmod_opt options[] = {
    [(int)Option::Transport] = ZTIME_TRANSPORT_OPTION,
    [(int)Option::Quantize] = { .name = "quantize", .help = "",
        ZMOD_VALUES((int)Note::Quarter, ZTIME_NOTES, "immediate") },
    [(int)Option::DurationNote] = { .name = "duration note", .help = "",
        ZMOD_VALUES((int)Note::Quarter, ZTIME_NOTES) },
    [(int)Option::DurationCount] = { .name = "duration count", .help = "",
        ZMOD_VALUES(0, "unlimited", "1", "2", "3", "4", "6", "8", "12", "16", "32") },
};
static_assert(options[(int)Option::DurationCount].nvalues == sizeof counts / sizeof *counts);

static constexpr zmod_jackdef jacks[] = {
    [(int)Jack::Request] = ZMOD_CV_IN(.name = "request", .help = ""),
    [(int)Jack::Gate] = ZMOD_CV_OUT(.name = "gate", .help = ""),
    [(int)Jack::Start] = ZMOD_CV_OUT(.name = "start", .help = ""),
    [(int)Jack::End] = ZMOD_CV_OUT(.name = "end", .help = ""),
};

static constexpr zmod_spec syncgate = {
    .fid = ZTIME_SYNC_GATE_FID,
    .quality = Quality::Ugly,
    .name = "Sync Gate",
    .category = ModuleCategory::Cv,
    .help = "",
    .options = options,
    .jacks = jacks,
    .metrics = {},
    .callbacks = { .init = gate_init, .process = gate_process },
};

ZMOD_REGISTER(syncgate);
