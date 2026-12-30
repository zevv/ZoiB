/*
 * Sync LFO — one unipolar CV sample per audio block.
 *
 * The transport supplies the position. We shape its grid phase directly
 * rather than advancing a local oscillator. A stopped transport holds the
 * waveform in place; only a grid crossing, start or reset can fire a pulse.
 */

#include "zmod_io.h"
#include "ztime_grid.h"


/* Panel */

enum { OUTPUT };
enum { ZTIME_NOTE_OPT, ZTIME_MUL_OPT, ZTIME_DIV_OPT, ZTIME_WAVE_OPT, ZTIME_ID_OPT };
enum { ZTIME_SAW, ZTIME_TRIANGLE, ZTIME_SQUARE, ZTIME_TRIGGER, ZTIME_SINE };

static void sync_fmt(zjack_t *jack, int32_t value, char *buf)
{
    const zinst_t *inst = jack->inst;
    const struct ztime_track *t = inst ? (const ztime_track *)inst->state : 0;
    unsigned id = inst ? ZTIME_ID(inst->opt[ZTIME_ID_OPT]) : 0;
    int same_id = t && t->id == id;
    zoib_result rv = !t ? ZOIB_ENOMEM : same_id ? t->result : ZOIB_OK;
    enum ztime_status status = same_id ? t->status : ZTIME_NONE;
    (void)value;

    ztime_info(ztime_label(buf, id), rv, status, t ? t->bpm : 0);
}

static void sync_init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;

    zmod_jack_at(inst, OUTPUT)->fmt = sync_fmt;
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(struct ztime_track));
}


/* Grid phase to waveform */

#define PHASE_HALF  0x40000000u    /* half a cycle in Q31 */
#define CV_HIGH     0x7fffffffu

/* The sine table takes a 16-bit phase and returns a bipolar sample. */
static uint32_t sine_cv(uint32_t phase)
{
    const int32_t sample = zmod_sine(phase >> 15);
    return ((uint32_t)sample ^ 0x80000000u) >> 1;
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

    unsigned id = ZTIME_ID(inst->opt[ZTIME_ID_OPT]);
    ztime_sample sample;
    auto grid = ztime_grid_read(t, id, rv, inst->opt[ZTIME_NOTE_OPT],
                                (inst->opt[ZTIME_MUL_OPT] & 7u) + 1,
                                (inst->opt[ZTIME_DIV_OPT] & 7u) + 1, sample);
    uint32_t cv = 0;

    if (grid.status == ZTIME_MATCH) {
        switch (inst->opt[ZTIME_WAVE_OPT]) {
        case ZTIME_TRIANGLE:
            /* Doubling the exact peak would set the sign bit. */
            cv = grid.phase < PHASE_HALF ? grid.phase : 0x80000000u - grid.phase;
            cv = cv == PHASE_HALF ? CV_HIGH : cv << 1;
            break;
        case ZTIME_SQUARE:
            cv = grid.phase < PHASE_HALF ? CV_HIGH : 0;
            break;
        case ZTIME_TRIGGER:
            cv = grid.fire ? CV_HIGH : 0;
            break;
        case ZTIME_SINE:
            cv = sine_cv(grid.phase);
            break;
        case ZTIME_SAW:
        default:
            cv = grid.phase;
            break;
        }
    }

    zmod_cv_out(inst, OUTPUT, (int32_t)cv);
}

static constexpr zmod_opt sync_lfo_options[] = {
    [ZTIME_NOTE_OPT] = {
        .name = "note",
        .help = "Bar follows meter; all note lengths follow quarter time.",
        ZMOD_VALUES(ZTIME_4TH, ZTIME_NOTES),
    },

    [ZTIME_MUL_OPT] = {
        .name = "mul",
        .help = "Cycles per span of div selected notes.",
        ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [ZTIME_DIV_OPT] = {
        .name = "div",
        .help = "Span in the selected note or bar units.",
        ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [ZTIME_WAVE_OPT] = {
        .name = "wave",
        .help = "Unipolar saw, triangle, square (50% duty), one-block trigger, or sine.",
        ZMOD_VALUES(ZTIME_SAW, "saw", "triangle", "square", "trigger", "sine"),
    },

    [ZTIME_ID_OPT] = ZTIME_TRANSPORT_OPTION,
};

static constexpr zmod_jackdef sync_lfo_jacks[] = {
    [OUTPUT] = ZMOD_CV_OUT(
        .name = "out",
        .help = "Unipolar CV. Continuous waves hold phase while stopped; trigger stays low. Zero without valid time.",
    ),
};

static constexpr zmod_spec sync_lfo = {
    .fid = ZTIME_SYNC_LFO_FID,
    .quality = ZOIB_GOOD,
    .name = "Sync LFO",
    .category = ZMOD_CV,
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
