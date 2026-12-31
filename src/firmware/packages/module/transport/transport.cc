/*
 * Transport — quarter notes and bars on the same clock.
 *
 * At 750 blocks per second, CV mode adds BPM ticks per block. Tap and
 * MIDI track phase on the same 45,000-tick quarter. A meter
 * change can start on a downbeat without moving the quarter-note grid.
 * Readers see the previous block, regardless of module order.
 */

#include "zmod_io.h"
#include "zgate.h"
#include "ztime_panel.h"
#include "ztempo.h"
#include "zdiv.h"


/* Controls and position */

namespace {
enum class Jack { Tempo, Run, Reset, Running, Start, Stop, ResetOut };
enum class Option { MeterBeats, MeterNote, TransportId, Clock, Outputs };
}

enum class ClockSource : uint8_t { RateCv, Tap, MidiSlave, MidiMaster };

static ClockSource clock_source(const zinst_t *inst)
{
    return (ClockSource)inst->opt[(int)Option::Clock];
}

constexpr int TAP_WINDOW = 16;

struct taps {
    struct ztime_block last;
    int32_t previous;
    uint32_t span;          /* fitted period = span / weight blocks */
    uint32_t remainder, fraction;
    uint16_t intervals[TAP_WINDOW]; /* newest first */
    uint16_t bpm;           /* rounded readout, not the playback rate */
    uint16_t period;        /* nearest block for phase correction */
    uint16_t weight, step, left;
    uint8_t count;          /* taps in gesture: first two steer phase only */
    uint8_t rising;
};

static unsigned tap_bpm(const struct taps *t)
{
    return t->bpm ? t->bpm : (unsigned)ZTEMPO_DEFAULT;
}

struct transport {
    struct ztime_cursor cursor;
    struct ztime_position position;
    struct ztime_publisher publisher;
    uint32_t owner;
    zoib_result result;
    enum ztime_status status;

    ztime_block observed;   /* last own snapshot sent to the CV outputs */
    uint32_t observed_reset;
    bool observed_running;
    uint16_t level;         /* tempo jack brightness */
    struct zgate_trigger reset;
    uint8_t exhausted;      /* a quarter or bar counter wrapped */
    uint8_t id;
    uint8_t panel;          /* tempo view and encoder click latch */
    uint8_t previous_turn;  /* stock rate-slider acceleration */
    uint8_t following;
    uint32_t epoch;         /* last observed port relocation */
    zoib_result output;     /* independent of named timeline validity */
    struct taps taps;
};


/* Panel — metronome and tempo display */

enum class TempoView : uint8_t { Bpm, Hz, Ms };
constexpr unsigned TEMPO_ARMED = 4;
constexpr unsigned TEMPO_DIM = 0x0800, TEMPO_BEAT = 0x5999, TEMPO_ACCENT = 0xffff;

static unsigned metronome(const struct ztime_position *p)
{
    if (!p->running)
        return TEMPO_DIM;

    unsigned width = ztime_bar_width(1, p->denom_shift);
    unsigned tick = p->bar_tick;
    int downbeat = tick < width;

    /* At most eight meter notes per bar. Recover the offset from the
     * actual position, including overshoot and reset, without division. */
    if (tick >= (width << 2))
        tick -= width << 2;
    if (tick >= (width << 1))
        tick -= width << 1;
    if (tick >= width)
        tick -= width;

    /* Flash for 60 ms (45 blocks), but never more than half a note. */
    unsigned flash = 45u * p->bpm;
    if (flash > (width >> 1))
        flash = width >> 1;

    return tick >= flash ? TEMPO_DIM : downbeat ? TEMPO_ACCENT : TEMPO_BEAT;
}

static uint32_t tempo_level(zjack_t *jack)
{
    const struct transport *s = jack->inst ? (const struct transport *)jack->inst->state : 0;
    return s && s->level ? s->level : TEMPO_DIM;
}

static void tempo_fmt(zjack_t *jack, int32_t value, char *buf)
{
    const zinst_t *inst = jack->inst;
    const struct transport *s = inst ? (const struct transport *)inst->state : 0;
    unsigned id = inst ? ZTIME_ID(inst->opt[(int)Option::TransportId]) : 0;

    buf = ztime_label(buf, id);
    if (!s || s->result != ZOIB_OK) {
        ztime_text(buf, "unavailable");
    } else if (s->id == id && s->status == ZTIME_CONFLICT) {
        ztime_text(buf, "conflict");
    } else if (clock_source(inst) == ClockSource::MidiMaster && s->output != ZOIB_OK) {
        ztime_text(buf, s->output == ZOIB_ECONFLICT ? "MIDI conflict" :
                        s->output == ZOIB_ELIMIT ? "SPP range" : "MIDI TX busy");
    } else {
        /* Stock passes unsigned Q0.32 bits: effective value or knob-only. */
        auto source = clock_source(inst);
        unsigned bpm = source == ClockSource::MidiSlave ? s->position.bpm :
                       source == ClockSource::Tap ? tap_bpm(&s->taps) : ztempo_bpm((uint32_t)value >> 1);
        if (!bpm) {
            ztime_text(buf, "waiting");
            return;
        }

        switch ((TempoView)(s->panel & ~TEMPO_ARMED)) {
        case TempoView::Hz:
            ztime_hz(buf, bpm);
            break;
        case TempoView::Ms:
            ztime_ms(buf, bpm);
            break;
        default:
            ztime_bpm(buf, bpm);
            break;
        }
    }
}

static inline int tempo_turn(zjack_t *jack, int detents, int push_fine)
{
    struct transport *s = jack->inst ? (struct transport *)jack->inst->state : 0;

    if (s) {
        /* A turn between push and release cancels the click. */
        if (detents)
            s->panel &= ~TEMPO_ARMED;
        else if (push_fine)
            s->panel |= TEMPO_ARMED;
        else if (s->panel & TEMPO_ARMED) {
            unsigned view = s->panel & ~TEMPO_ARMED;
            s->panel = view == (int)TempoView::Ms ? (unsigned)TempoView::Bpm : view + 1;
            return 1;
        }
    }

    auto source = clock_source(jack->inst);
    if (source == ClockSource::MidiSlave || source == ClockSource::Tap)
        return 1;
    /* Only the period text is reciprocal. Both views edit rate. */
    if (s && detents && s->panel != (int)TempoView::Bpm)
        return ztempo_rate_turn(&jack->knob, &s->previous_turn, detents, push_fine, zmod_shift_down());
    return ztempo_turn(&jack->knob, detents, push_fine);
}

static void run_fmt(zjack_t *jack, int32_t value, char *buf)
{
    ztime_text(buf, clock_source(jack->inst) == ClockSource::MidiSlave ? "midi in" :
                    zgate_display_high(value) ? "running" : "stopped");
}

static int run_turn(zjack_t *jack, int detents, int push)
{
    return clock_source(jack->inst) == ClockSource::MidiSlave || zgate_toggle_turn(jack, detents, push);
}

static void reset_fmt(zjack_t *jack, int32_t value, char *buf)
{
    ztime_text(buf, clock_source(jack->inst) == ClockSource::MidiSlave ? "midi in" :
                    zgate_display_high(value) ? "gate high" : "press to reset");
}

static int reset_turn(zjack_t *jack, int detents, int push)
{
    struct transport *s = (struct transport *)jack->inst->state;
    return !s || clock_source(jack->inst) == ClockSource::MidiSlave ||
           zgate_trigger_turn(&s->reset, detents, push);
}


/* Transport ownership */

static void transport_init(zinst_t *inst, const uint8_t *opts)
{
    struct transport *s = (struct transport *)zmod_alloc_state(inst, ZALLOC_SDRAM, sizeof *s);
    zjack_t *tempo = zmod_jack_at(inst, (int)Jack::Tempo);

    tempo->knob = ztempo_knob[ZTEMPO_DEFAULT - ZTEMPO_MIN];
    tempo->fmt = tempo_fmt;
    tempo->level = tempo_level;
    tempo->turn = tempo_turn;

    zjack_t *run = zmod_jack_at(inst, (int)Jack::Run);
    run->knob = 65535;
    run->fmt = run_fmt;
    run->turn = run_turn;

    zjack_t *reset = zmod_jack_at(inst, (int)Jack::Reset);
    reset->fmt = reset_fmt;
    reset->turn = reset_turn;

    if (s) {
        s->panel = (int)TempoView::Bpm;
        s->position.numerator = (opts[(int)Option::MeterBeats] & 7u) + 1u;
        s->position.denom_shift = (opts[(int)Option::MeterNote] & 3u) + 1u;
        s->result = zmod_time_acquire(&s->publisher, &s->owner);
    }
}

static void transport_free(zinst_t *inst)
{
    struct transport *s = (struct transport *)inst->state;

    if (s && s->owner) {
        /* The instance still owns this exact occupation at destruction. */
        (void)zmod_time_release(&s->publisher, s->owner);
    }
}


/* Advance and publish one block */

/* Reconstruct the bar grid on a seek or late join. Divide in groups of
 * 4*n quarters before scaling, so even long-running ports need no u64. */
static void locate(struct transport *s, const struct zclock_sample *c)
{
    struct ztime_position *p = &s->position;
    unsigned group = 4 * p->numerator;
    unsigned groups = zudiv(c->quarter, group);
    unsigned rest = (c->quarter - groups * group) * ZTIME_QUARTER + c->tick;
    unsigned width = ztime_bar_width(p->numerator, p->denom_shift);
    unsigned bars = zudiv(rest, width);
    if (groups > (0xffffffffu >> p->denom_shift))
        s->exhausted = 1;
    p->bar = (groups << p->denom_shift) + bars;
    p->bar_tick = rest - bars * width;
    p->quarter = c->quarter;
    p->quarter_tick = c->tick;
    ++p->reset;
}

/* Both sources cross the same local meter boundaries. */
static void advance_position(struct transport *s, unsigned ticks, unsigned numerator, unsigned shift)
{
    struct ztime_position *p = &s->position;
    unsigned width = ztime_bar_width(p->numerator, p->denom_shift);
    p->quarter_tick += ticks;
    p->bar_tick += ticks;
    if (p->quarter_tick >= ZTIME_QUARTER) {
        p->quarter_tick -= ZTIME_QUARTER;
        if (++p->quarter == 0)
            s->exhausted = 1;
    }
    if (p->bar_tick >= width) {
        p->bar_tick -= width;
        if (++p->bar == 0)
            s->exhausted = 1;
        p->numerator = numerator;
        p->denom_shift = shift;
    }
}

static zoib_result follow_midi(struct transport *s, unsigned numerator, unsigned shift)
{
    struct ztime_position *p = &s->position;
    struct zclock_sample c;
    zoib_result rv = zmod_clock_read(&c);
    if (rv != ZOIB_OK) {
        s->following = 0;
        return rv;
    }
    unsigned quarters = c.quarter - p->quarter;
    unsigned delta = quarters * ZTIME_QUARTER + c.tick - p->quarter_tick;
    if (!s->following || c.epoch != s->epoch || quarters > 1 || delta > ZTIME_MAX_STEP) {
        if (!s->following || !(c.quarter | c.tick)) {
            p->numerator = numerator;
            p->denom_shift = shift;
        }
        locate(s, &c);
    } else {
        advance_position(s, delta, numerator, shift);
    }
    s->following = 1;
    s->epoch = c.epoch;
    p->running = c.running;
    p->bpm = c.bpm;
    return ZOIB_OK;
}

/* Fit a straight line to tap times versus beat number. Written in terms
 * of intervals, its least-squares slope is a weighted mean: 1,1 for two
 * intervals (up to scale), 3,4,3 for three, etc. A single mistimed tap
 * lengthens one interval and shortens the next; use both, not just the
 * endpoints. At 16 intervals the weights sum to 816, so u32 suffices. */
static void tap_fit(struct taps *t, unsigned dt)
{
    unsigned n = t->count > TAP_WINDOW ? (unsigned)TAP_WINDOW : t->count;
    for (unsigned i = n - 1; i; --i)
        t->intervals[i] = t->intervals[i - 1];
    t->intervals[0] = dt;
    t->count = n + 1;
    if (n < 2)
        return; /* Keep the first interval, but wait for the third tap. */

    unsigned span = 0, weight = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned w = (i + 1) * (n - i);
        span += w * t->intervals[i];
        weight += w;
    }
    t->span = span;
    t->weight = weight;
    t->period = zudiv(span + (weight >> 1), weight);
    t->bpm = zudiv(ZTIME_QUARTER * weight + (span >> 1), span);
}

/* Treat the nearest quarter as the tap's reference (ties slow down).
 * Reach the following quarter one measured period from now, without
 * relocating the playhead. If the fastest safe step can't cover the
 * distance, re-evaluate on the predicted beat even without another tap. */
static void tap_plan(struct taps *t, unsigned phase)
{
    unsigned distance = ZTIME_QUARTER * t->weight, blocks = t->span;
    t->left = 0;
    if (phase) {
        /* Land on the nearest DSP block, then resume the exact fit. */
        blocks = t->left = t->period;
        distance = ZTIME_QUARTER - phase;
        if (phase > ZTIME_QUARTER / 2)
            distance += ZTIME_QUARTER;
        unsigned limit = ZTIME_MAX_STEP * blocks;
        if (distance > limit)
            distance = limit;
    }
    t->step = zudiv(distance, blocks);
    t->remainder = distance - t->step * blocks;
    t->fraction = 0;
}

/* Free-running retains sub-block precision, not the rounded period. */
static unsigned tap_step(struct taps *t)
{
    if (!t->period)
        return ZTEMPO_DEFAULT;
    unsigned blocks = t->left ? t->period : t->span;
    t->fraction += t->remainder;
    if (t->fraction < blocks)
        return t->step;
    t->fraction -= blocks;
    return t->step + 1u;
}

/* Measure at the current block's position, after applying the previous
 * step. A new measurement replaces rather than compounds any correction. */
static void tap_update(struct taps *t, struct ztime_block now, int32_t cv,
                       unsigned phase, int running, int reset)
{
    /* Stock LFO (5.41 0xffa04d0a -> 0x2d830) tests the raw cable sum.
     * First increase fires, first decrease rearms, plateaus do neither.
     * A 100% cable need not reproduce the source's exact high word. */
    int tap = cv > t->previous && !t->rising;
    if (cv != t->previous)
        t->rising = cv > t->previous;
    t->previous = cv;
    if (tap) {
        /* Even a single tap can align the initial 66 BPM clock. */
        if (!t->period) {
            t->span = ZTIME_QUARTER;
            t->weight = ZTEMPO_DEFAULT;
            t->period = (ZTIME_QUARTER + ZTEMPO_DEFAULT / 2) / ZTEMPO_DEFAULT;
        }
        /* A gap starts a fresh gesture, never a new rate. Test on the
         * edge so silence needs neither a timer nor a state transition. */
        unsigned dt = ztime_interval(now, t->last);
        t->last = now;
        if (t->count && dt >= ZTIME_QUARTER / ZTEMPO_MAX && dt <= ZTIME_QUARTER / ZTEMPO_MIN)
            tap_fit(t, dt);
        else
            t->count = 1;
        tap_plan(t, running ? phase : 0);
        return;
    }
    /* A stopped transport learns rate only. Never pay back phase error
     * from before Stop or Reset when playback continues. */
    if (reset || !running) {
        if (t->left || (reset && t->period))
            tap_plan(t, 0);
    } else if (t->left && !--t->left) {
        tap_plan(t, phase);
    }
}

/* Use the same previous block as Sync LFO and Sync Gate. Acquisition
 * restores the level without inventing a transition. Block zero is never
 * published. A different master may still claim our newly selected name. */
static void lifecycle(zinst_t *inst, transport *s, const ztime_sample *sample)
{
    constexpr int32_t high = 0x7fffffff;
    bool running = sample && sample->position.running;
    bool adjacent = sample && (s->observed.lo || s->observed.hi) &&
                    ztime_equal(s->observed, ztime_prev(sample->block));
    bool reset = adjacent && sample->position.reset != s->observed_reset;
    zmod_cv_out(inst, (int)Jack::Running, running ? high : 0);
    zmod_cv_out(inst, (int)Jack::Start, adjacent && running && !s->observed_running ? high : 0);
    zmod_cv_out(inst, (int)Jack::Stop, adjacent && !running && s->observed_running ? high : 0);
    zmod_cv_out(inst, (int)Jack::ResetOut, reset ? high : 0);
    s->observed = sample ? sample->block : ztime_block{};
    s->observed_running = running;
    s->observed_reset = sample ? sample->position.reset : 0;
}

static void transport_process(zinst_t *inst)
{
    struct transport *s = (struct transport *)inst->state;

    if (!s || !s->owner) {
        return;
    }

    enum ztime_dispatch dispatch;
    zoib_result rv = zmod_time_enter(&s->cursor, &dispatch);
    if (rv == ZOIB_OK && dispatch == ZTIME_SKIP) {
        return;
    }
    unsigned id = ZTIME_ID(inst->opt[(int)Option::TransportId]);
    bool outputs = inst->opt[(int)Option::Outputs];
    ztime_sample sample;
    if (rv == ZOIB_OK)
        rv = zmod_time_read(id, &s->status, outputs ? &sample : nullptr);
    if (outputs) {
        bool own = rv == ZOIB_OK && s->status == ZTIME_MATCH && sample.owner == s->owner;
        lifecycle(inst, s, own ? &sample : nullptr);
    }
    if (rv != ZOIB_OK || s->exhausted) {
        s->result = rv != ZOIB_OK ? rv : ZOIB_EIO;
        s->level = TEMPO_DIM;
        return;
    }

    struct ztime_position *p = &s->position;
    unsigned numerator = (inst->opt[(int)Option::MeterBeats] & 7u) + 1u;
    unsigned shift = (inst->opt[(int)Option::MeterNote] & 3u) + 1u;

    auto source = clock_source(inst);
    if (source != ClockSource::Tap) {
        s->taps.previous = s->taps.bpm = s->taps.rising = s->taps.count = 0;
        s->taps.period = s->taps.left = 0;
    }

    if (source == ClockSource::MidiSlave) {
        (void)zgate_trigger_read(&s->reset, 0); /* discard pending local presses */
        rv = follow_midi(s, numerator, shift);
    } else {
        int tap = source == ClockSource::Tap;
        unsigned running = zgate_high(inst, (int)Jack::Run);
        int reset = zgate_trigger_read(&s->reset, zgate_high(inst, (int)Jack::Reset));
        if (!tap) {
            int32_t tempo = zmod_control(inst, (int)Jack::Tempo);
            p->bpm = ztempo_bpm(tempo > 0 ? (uint32_t)tempo : 0);
        }
        if (reset) {
            ++p->reset;
            p->quarter = p->quarter_tick = p->bar = p->bar_tick = 0;
            p->numerator = numerator;
            p->denom_shift = shift;
        } else if (running && p->running) {
            advance_position(s, tap ? tap_step(&s->taps) : p->bpm, numerator, shift);
        }
        if (tap) {
            tap_update(&s->taps, s->cursor.stamp, zmod_cv_in(inst, (int)Jack::Tempo),
                       p->quarter_tick, running, reset);
            p->bpm = tap_bpm(&s->taps);
        }
        s->following = 0;
        p->running = running;
    }

    s->id = id;
    if (s->exhausted) {
        rv = ZOIB_EIO;
    }
    if (rv == ZOIB_OK) {
        rv = zmod_time_publish(&s->publisher, s->owner, id, p);
    }
    s->output = rv == ZOIB_OK && source == ClockSource::MidiMaster
                    ? zmod_clock_master(id, s->owner) : ZOIB_OK;
    s->result = rv;
    s->level = rv != ZOIB_OK || s->status == ZTIME_CONFLICT ? TEMPO_DIM : metronome(p);
}

static constexpr zmod_opt transport_options[] = {
    [(int)Option::MeterBeats] = {
        .name = "meter beats",
        .help = "Top of meter. Latest requested meter takes effect on the next old downbeat, or reset.",
        ZMOD_VALUES(3, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [(int)Option::MeterNote] = {
        .name = "meter note",
        .help = "Bottom of meter. A stopped Transport keeps its old meter until reset or the next downbeat.",
        ZMOD_VALUES(1, "2", "4", "8", "16"),
    },

    [(int)Option::TransportId] = ZTIME_TRANSPORT_OPTION,
    [(int)Option::Clock] = {
        .name = "clock",
        .help = "CV sets rate. Tap aligns each quarter pulse; three taps set tempo. MIDI in follows transport. MIDI out sends clock while running.",
        ZMOD_VALUES((int)ClockSource::RateCv, "CV", "tap", "midi in", "midi out"),
    },
    [(int)Option::Outputs] = { .name = "outputs", .help = "", ZMOD_VALUES(0, "off", "on") },
};

static constexpr zmod_jackdef transport_jacks[] = {
    [(int)Jack::Tempo] = ZMOD_CV_IN(
        .name = "tempo",
        .help = "Stock exponential rate CV. 20 to 300 BPM, default 66. Click for BPM, Hz or ms. Turn left again at minimum for zero bias.",
    ),

    [(int)Jack::Run] = ZMOD_CV_IN(
        .name = "run",
        .help = "Press to toggle. Right runs, left stops. Defaults running. Set stopped for an external gate. Threshold 0.5.",
    ),

    [(int)Jack::Reset] = ZMOD_CV_IN(
        .name = "reset",
        .help = "Press the encoder or send a rising gate at 0.5 to return to zero and apply the requested meter.",
    ),
    [(int)Jack::Running] = ZMOD_CV_OUT(.when = (int)Option::Outputs, .mask = 2, .name = "running", .help = ""),
    [(int)Jack::Start] = ZMOD_CV_OUT(.when = (int)Option::Outputs, .mask = 2, .name = "start", .help = ""),
    [(int)Jack::Stop] = ZMOD_CV_OUT(.when = (int)Option::Outputs, .mask = 2, .name = "stop", .help = ""),
    [(int)Jack::ResetOut] = ZMOD_CV_OUT(.when = (int)Option::Outputs, .mask = 2, .name = "reset out", .help = ""),
};

static constexpr zmod_spec transport = {
    .fid = ZTIME_TRANSPORT_FID,
    .quality = Quality::Good,
    .name = "Transport",
    .category = ModuleCategory::Cv,
    .help = "Time transport master",
    .options = transport_options,
    .jacks = transport_jacks,
    .metrics = {},
    .callbacks = {
        .init = transport_init,
        .process = transport_process,
        .free = transport_free,
    },
};

ZMOD_REGISTER(transport);
