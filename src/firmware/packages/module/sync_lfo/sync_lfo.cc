/*
 * Sync LFO — one unipolar CV sample per audio block.
 *
 * The transport supplies the position. We shape its grid phase directly
 * rather than advancing a local oscillator. A stopped transport holds the
 * waveform in place; only a grid crossing, start or reset can fire a pulse.
 */

#include "zmod_io.h"
#include "ztime_grid.h"
#include "zdiv.h"


/* Panel */

namespace {
enum class Jack { Phase, Swing, Output };
enum class Option { Note, Mul, Div, Wave, Id, PhaseInput, SwingControl };
}

enum class Wave : uint8_t { Saw, Triangle, Square, Trigger, Sine };

static void sync_fmt(zjack_t *jack, int32_t value, char *buf)
{
    const zinst_t *inst = jack->inst;
    const struct ztime_track *t = inst ? (const ztime_track *)inst->state : 0;
    unsigned id = inst ? ZTIME_ID(inst->opt[(int)Option::Id]) : 0;
    int same_id = t && t->id == id;
    zoib_result rv = !t ? ZOIB_ENOMEM : same_id ? t->result : ZOIB_OK;
    enum ztime_status status = same_id ? t->status : ZTIME_NONE;
    (void)value;

    ztime_info(ztime_label(buf, id), rv, status, t ? t->bpm : 0);
}

#define KNOB_CENTER 32768

/* An absent jack has no item. Phase and swing are neutral at the center. */
static void sync_init(zinst_t *inst, const uint8_t *opts)
{
    zmod_jack_at(inst, (int)Jack::Output)->fmt = sync_fmt;
    if (opts[(int)Option::PhaseInput])
        zmod_jack_at(inst, (int)Jack::Phase)->knob = KNOB_CENTER;
    if (opts[(int)Option::SwingControl])
        zmod_jack_at(inst, (int)Jack::Swing)->knob = KNOB_CENTER;
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(struct ztime_track));
}


/* Grid phase to waveform */

#define PHASE_QUARTER 0x20000000u  /* a quarter cycle in Q31 */
#define PHASE_HALF    0x40000000u
#define PHASE_MASK    0x7fffffffu
#define CV_HIGH       0x7fffffffu

/* Stock phase input: 2 (u - 0.5) cycles for control u, so the center is no
 * shift. Modulo one cycle the -1 vanishes and 2 u is the control doubled. */
static uint32_t phase_offset(int32_t control)
{
    return ((uint32_t)control << 1) & PHASE_MASK;
}

/* The sine table takes a 16-bit phase and returns a bipolar sample. A
 * quarter cycle ahead starts the sine at its peak, falling, as stock. */
static uint32_t sine_cv(uint32_t phase)
{
    const int32_t sample = zmod_sine(((phase + PHASE_QUARTER) & PHASE_MASK) >> 15);
    return ((uint32_t)sample ^ 0x80000000u) >> 1;
}

/* Stock LFO swing (0x22cb4): two segments through the knee (0xffff - s, s)
 * on a 16-bit phase. s = 0x8000 is about the identity. */
static uint32_t swing(uint32_t phase, int32_t control)
{
    const unsigned s = control < 0 ? 0 : (unsigned)control >> 15;
    const unsigned x = phase >> 15, k = 0xffff - s;
    unsigned w;

    if (x < k)
        w = zudiv(x * s, k);
    else
        w = s ? s + zudiv((x - k) * (0xffff - s), s) : 0xffff;
    return w << 15;
}

static void sync_process(zinst_t *inst)
{
    struct ztime_track *t = (ztime_track *)inst->state;

    if (!t) {
        return;
    }

    enum ztime_dispatch dispatch;
    zoib_result rv = zmod_time_enter(&t->cursor, &dispatch);
    if (rv == ZOIB_OK && dispatch == ZTIME_SKIP) {
        return;
    }

    unsigned id = ZTIME_ID(inst->opt[(int)Option::Id]);
    uint32_t offset = inst->opt[(int)Option::PhaseInput]
                          ? phase_offset(zmod_control(inst, (int)Jack::Phase)) : 0;
    ztime_sample sample;
    auto grid = ztime_grid_read(t, id, rv, (Note)inst->opt[(int)Option::Note],
                                (inst->opt[(int)Option::Mul] & 7u) + 1,
                                (inst->opt[(int)Option::Div] & 7u) + 1, offset, sample);
    uint32_t cv = 0;

    if (grid.status == ZTIME_MATCH) {
        if (inst->opt[(int)Option::SwingControl])
            grid.phase = swing(grid.phase, zmod_control(inst, (int)Jack::Swing));

        switch ((Wave)inst->opt[(int)Option::Wave]) {
        case Wave::Triangle:
            /* Peak at the start, zero at half a cycle, as stock. Doubling
             * the exact peak would set the sign bit. */
            cv = grid.phase < PHASE_HALF ? PHASE_HALF - grid.phase : grid.phase - PHASE_HALF;
            cv = cv == PHASE_HALF ? CV_HIGH : cv << 1;
            break;
        case Wave::Square:
            cv = grid.phase < PHASE_HALF ? CV_HIGH : 0;
            break;
        case Wave::Trigger:
            cv = grid.fire ? CV_HIGH : 0;
            break;
        case Wave::Sine:
            cv = sine_cv(grid.phase);
            break;
        case Wave::Saw:
        default:
            cv = grid.phase;
            break;
        }
    }

    zmod_cv_out(inst, (int)Jack::Output, (int32_t)cv);
}

static constexpr zmod_opt sync_lfo_options[] = {
    [(int)Option::Note] = {
        .name = "note",
        .help = "Bar follows meter; all note lengths follow quarter time.",
        ZMOD_VALUES((int)Note::Quarter, ZTIME_NOTES),
    },

    [(int)Option::Mul] = {
        .name = "mul",
        .help = "Cycles per span of div selected notes.",
        ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [(int)Option::Div] = {
        .name = "div",
        .help = "Span in the selected note or bar units.",
        ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [(int)Option::Wave] = {
        .name = "wave",
        .help = "Unipolar saw, triangle, square (50% duty), one-block trigger, or sine.",
        ZMOD_VALUES((int)Wave::Saw, "saw", "triangle", "square", "trigger", "sine"),
    },

    [(int)Option::Id] = ZTIME_TRANSPORT_OPTION,

    [(int)Option::PhaseInput] = {
        .name = "phase input",
        .help = 0,
        ZMOD_VALUES(0, "off", "on"),
    },

    [(int)Option::SwingControl] = {
        .name = "swing control",
        .help = 0,
        ZMOD_VALUES(0, "off", "on"),
    },
};

static constexpr zmod_jackdef sync_lfo_jacks[] = {
    [(int)Jack::Phase] = ZMOD_CV_IN(.when = (int)Option::PhaseInput, .mask = 2, .name = "phase", .help = ""),
    [(int)Jack::Swing] = ZMOD_CV_IN(.when = (int)Option::SwingControl, .mask = 2, .name = "swing", .help = ""),
    [(int)Jack::Output] = ZMOD_CV_OUT(
        .name = "out",
        .help = "Unipolar CV. Continuous waves hold phase while stopped; trigger stays low. Zero without valid time.",
    ),
};

static constexpr zmod_spec sync_lfo = {
    .fid = Fid::SyncLfo,
    .quality = Quality::Good,
    .name = "Sync LFO",
    .category = ModuleCategory::Cv,
    .help = "Transport-synced modulation and trigger pulses.",
    .options = sync_lfo_options,
    .jacks = sync_lfo_jacks,
    .metrics = {},
    .callbacks = {
        .init = sync_init,
        .process = sync_process,
    },
};

ZMOD_REGISTER(sync_lfo);
