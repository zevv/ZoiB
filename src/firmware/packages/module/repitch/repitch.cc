/*
 * Repitch — Waveform Similarity Overlap-Add (WSOLA), 48 kHz mono.
 *
 * We write one sample per tick and read at the requested rate. A head's
 * age is its distance behind the writer, so each tick adds 1 - rate:
 *
 *     older                                              newer
 *    old trigger ------------- head --------- young trigger ----- writer
 *                      slower ←    → faster                       age 0
 *
 * At either trigger we find a similar stretch of audio in the opposite
 * direction and crossfade to it. Both heads move at the same rate.
 * The lowest note determines how far we search and how much delay we need.
 */

#include "zmod_io.h"
#include "zdsp.h"

#include "repitch_steps.h"
#include "repitch_tables.h"


/* Controls and time scales */

namespace {
enum class Jack { AudioIn, Shift, AudioOut };
enum class Option { LowestNote };
}

#define ONE             ZF_Q16_ONE    /* one sample of delay, or unity rate */
#define MAX_RATE        (32 * ONE)
#define SLEW            384           /* maximum Q16 rate change per tick */
#define OCTAVE_SCALE    10            /* 0.1 of the control range per octave */

#define FADE            64            /* steps on the crossfade curve */
#define YOUNG_TRIGGER   128           /* samples behind the writer */
#define PHASE_STEP      (ONE / REPITCH_PHASES)

/* Search windows are specified in full-rate samples. */
#define DECIM_SHIFT     3
#define DECIM           (1 << DECIM_SHIFT)
#define COARSE_AHEAD    48            /* newest end of the coarse window */
#define FINE_BEFORE     24            /* oldest end of the fine window */
#define FINE_LENGTH     96

/* Periods in samples, in the same order as the lowest-note option. */
#define LONGEST_PERIOD  1746

static const int periods[] = {
    LONGEST_PERIOD,    /* A0 */
    1556,              /* B0 */
    1165,              /* E1 */
    873,               /* A1 */
    778,               /* B1 */
    583,               /* E2 */
    437,               /* A2 */
};

constexpr int LOWEST_COUNT   = sizeof periods / sizeof periods[0];
constexpr int LOWEST_DEFAULT = 2; /* E1 */

#ifdef REPITCH_CHECK
#define CHECK(ok)                 \
    do {                          \
        if (!(ok))                \
            __builtin_trap();     \
    } while (0)
#else
#define CHECK(ok) ((void)sizeof(ok))
#endif


/* History and playback state */

#define RING_SIZE          4096
#define RING_MASK          (RING_SIZE - 1)
#define COARSE_SIZE        (RING_SIZE / DECIM)
#define COARSE_MASK        (COARSE_SIZE - 1)
#define COARSE_WINDOW_MAX  (LONGEST_PERIOD / (4 * DECIM))

/* The search spans ½..1½ periods and favors one period on ties. */
struct lag_range {
    int preferred;
    int min;
    int max;
};

struct repitch {
    unsigned write;          /* current input sample in the full-rate ring */
    unsigned filled;         /* valid history, including the current sample */

    /* Derived from the lowest note. All distances are in samples. */
    unsigned lowest;
    struct lag_range lags;
    int coarse_length;       /* count of decimated samples */
    int old_trigger;
    int initial_delay;

    /* Only the outgoing head is active when remain is zero. */
    zq16_t age;
    zq16_t next;             /* incoming head age during a fade */
    zq16_t rate;
    unsigned remain;         /* fade steps, not samples */
    unsigned stride;         /* fade steps per sample */

    /* Running sums of two cascaded box filters. */
    int32_t box1;
    int32_t box2;
    int32_t box_history[DECIM];

    /* Mirror each ring's prefix after its end. Every search window and
     * FIR row can then read straight through a wrap. */
    zq31_t ring[RING_SIZE + FINE_LENGTH - 1];
    int32_t coarse[COARSE_SIZE + COARSE_WINDOW_MAX - 1];
};

/* Round 1½ periods up to the coarse grid. */
#define MAX_LAG(period) \
    (((3 * (period) + 2 * DECIM - 1) / (2 * DECIM)) * DECIM)

#define OLDEST_TRIGGER  (YOUNG_TRIGGER + MAX_LAG(LONGEST_PERIOD) + FADE + DECIM)
#define FIR_PAST        (REPITCH_TAPS / 2 - 1)
#define FIR_FUTURE      (REPITCH_TAPS / 2)

ZOIB_ASSERT(RING_SIZE >= DECIM && (RING_SIZE & (RING_SIZE - 1)) == 0,
            repitch_ring_masks);

/* The old head can overshoot by one sample, then drift for a full fade. */
ZOIB_ASSERT(OLDEST_TRIGGER + 1 + FADE + FIR_PAST <= RING_MASK &&
            OLDEST_TRIGGER + 1 + FINE_BEFORE <= RING_MASK &&
            OLDEST_TRIGGER + 1 + COARSE_WINDOW_MAX * DECIM <= RING_MASK,
            repitch_max_history);

static unsigned lowest_note(uint8_t option)
{
    return option < LOWEST_COUNT ? option : (unsigned)LOWEST_DEFAULT;
}

static void repitch_reset(struct repitch *s, unsigned lowest)
{
    int period = periods[lowest];

    /* An edit or revert reuses the allocation. Invalidate both histories
     * and their mirrors without clearing the audio buffers. */
    s->write = 0;
    s->filled = 0;

    /* Search from ½ to 1½ periods, rounding outwards on the coarse grid. */
    s->lowest = lowest;
    s->lags.preferred = period;
    s->lags.min = (period / (2 * DECIM)) * DECIM;
    s->lags.max = MAX_LAG(period);
    s->coarse_length = period / (4 * DECIM);

    CHECK(s->coarse_length > 0 && s->coarse_length <= COARSE_WINDOW_MAX);

    s->old_trigger = YOUNG_TRIGGER + s->lags.max + FADE + DECIM;
    s->initial_delay = (YOUNG_TRIGGER + s->old_trigger) / 2;

    s->age = s->initial_delay * ONE;
    s->next = 0;
    s->rate = ONE;
    s->remain = 0;
    s->stride = 1;

    s->box1 = 0;
    s->box2 = 0;

    for (int i = 0; i < DECIM; ++i)
        s->box_history[i] = 0;
}


/* Panel — semitones and cents */

ZOIB_ASSERT(2 * REPITCH_CENTS_LIMIT == OCTAVE_SCALE * 12 * REPITCH_CENTS_PER_ST,
            repitch_control_span);

static char *repitch_digits(char *buf, unsigned n, int pad)
{
    unsigned tens = n * 103u >> 10;     /* exact floor(n / 10) for n <= 99 */

    if (pad || tens)
        *buf++ = '0' + tens;

    *buf++ = '0' + (n - 10 * tens);
    return buf;
}

/* Display the supplied unsigned Q0.32 value, not the current jack state.
 * Example: +6.88 semitones is written as "+7st-12c". */
static void repitch_fmt(zjack_t *jack, int32_t value, char *buf)
{
    constexpr int SPAN = 2 * REPITCH_CENTS_LIMIT;

    int32_t delta = (int32_t)((uint32_t)value - 0x80000000u);
    int32_t whole;
    uint32_t fraction;
    (void)jack;

    /* Magnitude in cents. Negate the scale, not delta: the lower rail
     * is INT32_MIN. */
    zf_mul64(delta, delta < 0 ? -SPAN : SPAN, &whole, &fraction);

    /* Choose the nearest semitone before rounding the residual cents.
     * The reciprocal gives exact floor(n / 100) on 0..6050. */
    unsigned semitones = (whole + 50) * 5243u >> 19;
    int cents = whole + (fraction >= 0x80000000u) - (int)semitones * 100;

    if (semitones)
        *buf++ = delta < 0 ? '-' : '+';

    buf = repitch_digits(buf, semitones, 0);
    *buf++ = 's';
    *buf++ = 't';

    if (delta < 0)
        cents = -cents;

    *buf++ = cents < 0 ? '-' : '+';
    buf = repitch_digits(buf, zf_abs(cents), 1);
    *buf++ = 'c';
    *buf = '\0';
}

static int repitch_turn(zjack_t *jack, int detents, int push_fine)
{
    if (!detents)
        return 0;       /* Encoder push/release, not a turn. */

    int shift = zmod_shift_down();

    if (!shift && push_fine)
        return 0;       /* Leave encoder-push fine adjustment to the firmware. */

    jack->knob = repitch_step_knob(jack->knob, detents, shift);
    return 1;
}

static void repitch_init(zinst_t *inst, const uint8_t *opts)
{
    struct repitch *s = (repitch *)zmod_alloc_state(inst, ZALLOC_SDRAM, sizeof *s);
    zjack_t *shift = zmod_jack_at(inst, (int)Jack::Shift);

    shift->knob = REPITCH_KNOB_CENTER;
    shift->fmt = repitch_fmt;
    shift->turn = repitch_turn;

    if (s)
        repitch_reset(s, lowest_note(opts[(int)Option::LowestNote]));
}


/* Control to playback rate */

/* rate = 2^(10 * (control - 0.5)). The table covers just two octaves,
 * from ½x to 2x. Reuse it across the full range by scaling its output:
 *
 *     octaves     -5..-3    -3..-1    -1..+1    +1..+3    +3..+5
 *     scale         1/16       1/4         1         4        16
 */
static zq16_t target_rate(zq31_t control)
{
    int32_t band;
    uint32_t phase;

    /* One full turn of the low word spans two Q31 octaves. */
    zf_mul64(control > 0 ? control : 0, OCTAVE_SCALE, &band, &phase);
    band -= OCTAVE_SCALE / 4;
    CHECK(band >= -2 && band <= 2);

    /* The phase holds a 6-bit table index, a 16-bit interpolation weight
     * and 10 extra bits needed only when scaling up. */
    unsigned index = phase >> 26;
    unsigned weight = (phase >> 10) & 0xffff;
    unsigned base = repitch_exp2_q16[index];
    unsigned rise = repitch_exp2_q16[index + 1] - repitch_exp2_q16[index];
    unsigned part = weight * rise;

    /* Round once, after scaling. When scaling down, the rounding threshold
     * is an integer in table units, so the low 16 bits cannot affect it. */
    if (band < 0) {
        int down = -2 * band;
        unsigned half = 1u << (down - 1);

        return (base + (part >> 16) + half) >> down;
    }

    if (band > 0) {
        int up = 2 * band;
        unsigned tail = phase & 0x3ff;

        /* Even the largest table step times the weight and 16 fits a word.
         * Restoring the tail here lets the upper rail reach exactly 32x. */
        base <<= up;
        part = (part << up) + ((tail * rise) >> (10 - up));
    }

    return base + ((part + 32768) >> 16);
}


/* Record and resample */

/* Leave the writer on this sample until both heads have read it. */
static inline void record(struct repitch *s, zq31_t input)
{
    unsigned write = s->write;
    unsigned slot = write & (DECIM - 1);
    zq31_t leaving = 0;

    if (s->filled >= DECIM)
        leaving = s->ring[(write - DECIM) & RING_MASK];

    s->ring[write] = input;
    if (write < FINE_LENGTH - 1)
        s->ring[RING_SIZE + write] = input;

    if (s->filled < RING_SIZE)
        ++s->filled;

    /* Two causal length-8 box filters before 8:1 decimation. Each sum
     * adds the newest input and subtracts the one leaving its window. */
    s->box1 += (input >> 16) - (leaving >> 16);
    s->box2 += s->box1 - s->box_history[slot];
    s->box_history[slot] = s->box1;

    if (slot == 0) {
        unsigned index = write >> DECIM_SHIFT;
        int32_t sample = s->box2 >> (2 * DECIM_SHIFT);

        s->coarse[index] = sample;
        if (index < COARSE_WINDOW_MAX - 1)
            s->coarse[COARSE_SIZE + index] = sample;
    }
}

ZOIB_ASSERT(REPITCH_TAPS % 2 == 0 && REPITCH_TAPS <= FINE_LENGTH,
            repitch_fir_fits_mirror);

ZOIB_ASSERT(REPITCH_PHASES >= 2 && ONE % REPITCH_PHASES == 0 &&
            (REPITCH_PHASES & (REPITCH_PHASES - 1)) == 0,
            repitch_phase_grid);

ZOIB_ASSERT((REPITCH_BANKS - 1) * REPITCH_BANK_STEP == ONE &&
            (REPITCH_BANK_STEP & (REPITCH_BANK_STEP - 1)) == 0 &&
            REPITCH_BANK_STEP <= 32768,
            repitch_fir_rate_grid);

static zq31_t read_head(const struct repitch *s, zq16_t age)
{
    /* Round to the nearest 1/64 sample, including the carry. Age counts
     * backwards, but the FIR phase advances forwards from the center tap. */
    zq16_t biased = age - PHASE_STEP / 2;
    unsigned center_age = zf_ceil_q16(biased);
    unsigned center = s->write - center_age;
    unsigned phase = (uint16_t)(-biased) / PHASE_STEP;

    CHECK(center_age >= FIR_FUTURE && center_age + FIR_PAST <= RING_MASK);

    /* Bank zero at integer phase is an exact Q31 delay. */
    if (s->rate <= ONE && phase == 0)
        return center_age < s->filled ? s->ring[center & RING_MASK] : 0;

    /* Before the ring fills, missing samples form a prefix of zeros.
     * Skip the same prefix in the audio and the coefficient rows. */
    unsigned skip = 0;

    if (center_age + FIR_PAST >= s->filled) {
        skip = center_age + FIR_PAST + 1 - s->filled;
        if (skip >= REPITCH_TAPS)
            return 0;
    }

    /* Banks span 1x..2x. Outside that range hold the nearest endpoint. */
    unsigned offset = zf_clamp(s->rate - ONE, 0, ONE);
    unsigned bank = offset / REPITCH_BANK_STEP;
    unsigned weight = (offset % REPITCH_BANK_STEP) * (32768 / REPITCH_BANK_STEP);

    unsigned taps = REPITCH_TAPS - skip;
    const zq31_t *samples = s->ring + ((center - FIR_PAST + skip) & RING_MASK);
    const int16_t *lower = repitch_fir[bank][phase] + skip;

    if (!weight)
        return zdsp_fir_q14(samples, lower, taps);

    const int16_t *upper = repitch_fir[bank + 1][phase] + skip;
    return zdsp_fir_blend_q14(samples, lower, upper, taps, weight);
}


/* Integer waveform match */

/* Moving to older audio increases the head's age, but decreases its index. */
enum class Direction { Older = 1, Newer = -1 };
enum class Resolution { Coarse, Fine };

struct score {
    int32_t error;       /* sum of absolute differences */
    int32_t amplitude;   /* sum of both windows' absolute amplitudes */
};

/* Minimize error / amplitude. Break ties by distance to the preferred lag. */
static inline int better(struct score candidate, struct score best,
                         int lag, int best_lag, int preferred)
{
    int order = zf_cmp_products(candidate.error, best.amplitude,
                                best.error, candidate.amplitude);

    if (order != 0)
        return order < 0;

    return zf_abs(lag - preferred) < zf_abs(best_lag - preferred);
}

/* Both passes take ages and lags in full-rate samples. Only the coarse
 * ring is decimated; only the full-rate ring still needs conversion to Q15. */
static ZDSP_INLINE int search(const struct repitch *s, Resolution pass,
                              int oldest, Direction dir, int lo, int hi,
                              int preferred)
{
    const int32_t *ring = pass == Resolution::Coarse ? s->coarse        : s->ring;
    unsigned mask       = pass == Resolution::Coarse ? COARSE_MASK      : RING_MASK;
    int length          = pass == Resolution::Coarse ? s->coarse_length : FINE_LENGTH;
    int sample_shift    = pass == Resolution::Coarse ? 0                : 16;
    int index_shift     = pass == Resolution::Coarse ? DECIM_SHIFT      : 0;

    /* Windows run oldest to newest. The reference stays put while the
     * candidate slides one ring slot per search step. */
    unsigned ref = (s->write - (unsigned)oldest) >> index_shift;
    unsigned pos = ref - (unsigned)((int)dir * (lo >> index_shift));
    const int32_t *reference = ring + (ref & mask);
    const int32_t *candidate = ring + (pos & mask);

    int32_t ref_amp = zdsp_l1(reference, length, sample_shift);
    int32_t amp = zdsp_l1(candidate, length, sample_shift);
    int leaving = dir == Direction::Older ? length - 1 : 0;
    int entering = length - 1 - leaving;

    /* Every valid score lies in [0, 1], including silence against silence. */
    struct score best = { .error = 2, .amplitude = 1 };
    int best_lag = preferred;
    int lag = lo;

    for (;;) {
        struct score current = {
            .error = zdsp_sad(reference, candidate, length, sample_shift),
            .amplitude = ref_amp + amp,
        };

        if (!current.amplitude)
            current.amplitude = 1;

        if (better(current, best, lag, best_lag, preferred)) {
            best = current;
            best_lag = lag;
        }

        lag += 1 << index_shift;
        if (lag > hi)
            return best_lag;

        /* Update the norm at the two edges instead of rescanning the window. */
        amp -= zf_abs(candidate[leaving] >> sample_shift);
        pos -= (unsigned)dir;
        candidate = ring + (pos & mask);
        amp += zf_abs(candidate[entering] >> sample_shift);
    }
}


/* Subsample alignment */

constexpr int FIT_STRIDE = 4;
constexpr int FIT_COUNT  = FINE_LENGTH / FIT_STRIDE;
constexpr int FIT_LIMIT  = 8191;

ZOIB_ASSERT(FIT_COUNT > 0 && FIT_COUNT <= 0x7fffffff / FIT_LIMIT / FIT_LIMIT,
            repitch_fit_accumulator);

/* Convert 2 * projection / slope_energy to the nearest FIR phase.
 * Never move more than half a sample from the integer match. */
static unsigned nearest_phase(unsigned projection, unsigned slope_energy)
{
    if (projection >= (slope_energy + 3) / 4)
        return REPITCH_PHASES / 2;

    /* Seven steps of binary long division. The remainder stays below
     * slope_energy <= INT32_MAX, so doubling it fits an unsigned word. */
    unsigned remainder = projection;
    unsigned phase = 0;

    for (unsigned scale = 2 * REPITCH_PHASES; scale > 1; scale >>= 1) {
        remainder <<= 1;
        phase <<= 1;

        if (remainder >= slope_energy) {
            remainder -= slope_energy;
            ++phase;
        }
    }

    return phase + (2 * remainder >= slope_energy);
}

/* Fit a small time advance to the candidate with one least-squares step.
 * For a centered difference d, candidate(t + u) ≈ candidate(t) + u*d/2.
 * If the fit is unreliable, keep the integer lag. */
static int fractional_offset(const zq31_t *reference, const zq31_t *candidate)
{
    int cross = 0;
    int slope_energy = 0;
    int error_energy = 0;

    /* Sample 24 triplets. All three points stay inside the valid window. */
    for (int i = FIT_STRIDE / 2; i < FIT_COUNT * FIT_STRIDE; i += FIT_STRIDE) {
        int error = (reference[i] >> 16) - (candidate[i] >> 16);
        int slope = (candidate[i + 1] >> 16) - (candidate[i - 1] >> 16);

        if (zf_abs(error) > FIT_LIMIT || zf_abs(slope) > FIT_LIMIT)
            return 0;

        cross += error * slope;
        slope_energy += slope * slope;
        error_energy += error * error;
    }

    /* Reject flat signals and mismatches larger than a sample of motion. */
    if (slope_energy < 4 * FIT_COUNT || error_energy > slope_energy / 4)
        return 0;

    /* The projection must explain at least half the error energy.
     * By Cauchy-Schwarz and the gate above, 2 * projection <= slope_energy. */
    int projection = zf_abs(cross);

    if (zf_cmp_products(projection, 2 * projection, error_energy, slope_energy) < 0)
        return 0;

    int phase = nearest_phase(projection, slope_energy);
    return cross < 0 ? -phase : phase;
}


/* Splice selection */

/* At startup only a jump to older audio can run out of history. Clip the
 * upper lag, leaving the search order and coarse grid alignment intact. */
static int available_lag(const struct repitch *s, Direction dir, int oldest, int hi)
{
    int available = (int)s->filled - oldest - 1;
    return dir == Direction::Older && hi > available ? available : hi;
}

static int coarse_lag(const struct repitch *s, Direction dir, int anchor)
{
    const struct lag_range *lags = &s->lags;

    /* Align the newest end of the window to the last decimated sample. */
    unsigned index = s->write - (unsigned)anchor;
    int alignment = (index + COARSE_AHEAD) & (DECIM - 1);
    int newest = anchor - COARSE_AHEAD + alignment;
    int oldest = newest + (s->coarse_length - 1) * DECIM;

    CHECK(newest >= 0 && oldest <= RING_MASK);
    CHECK(newest + (dir == Direction::Older ? lags->min : -lags->max) >= 0);
    CHECK(oldest + (dir == Direction::Older ? lags->max : -lags->min) <= RING_MASK);

    int hi = available_lag(s, dir, oldest, lags->max);

    if (oldest >= (int)s->filled || hi < lags->min)
        return lags->preferred;

    return search(s, Resolution::Coarse, oldest, dir, lags->min, hi, lags->preferred);
}

static zq16_t splice(const struct repitch *s, Direction dir)
{
    const struct lag_range *lags = &s->lags;
    int anchor = zf_ceil_q16(s->age);
    int lag = coarse_lag(s, dir, anchor);
    int phase = 0;

    /* Refine within one coarse step of the winner, at full sample rate. */
    int oldest = anchor + FINE_BEFORE;
    int lo = lag - (DECIM - 1);
    int hi = lag + (DECIM - 1);

    if (lo < lags->min)
        lo = lags->min;
    if (hi > lags->max)
        hi = lags->max;

    CHECK(oldest >= FINE_LENGTH - 1 && oldest <= RING_MASK);
    CHECK(oldest + (dir == Direction::Older ? lo : -hi) >= FINE_LENGTH - 1);
    CHECK(oldest + (dir == Direction::Older ? hi : -lo) <= RING_MASK);

    hi = available_lag(s, dir, oldest, hi);

    if (oldest < (int)s->filled && lo <= hi) {
        lag = search(s, Resolution::Fine, oldest, dir, lo, hi, lags->preferred);

        unsigned ref = s->write - (unsigned)oldest;
        unsigned pos = ref - (unsigned)((int)dir * lag);

        phase = fractional_offset(s->ring + (ref & RING_MASK),
                                  s->ring + (pos & RING_MASK));

        /* A fractional correction must not cross either lag limit. */
        if ((lag == lags->min && (int)dir * phase > 0) ||
            (lag == lags->max && (int)dir * phase < 0))
            phase = 0;
    }

    /* A positive phase advances time, reducing age in either direction. */
    return (int)dir * lag * ONE - phase * PHASE_STEP;
}


/* Playback bounds */

#define MAX_CLOSING     (MAX_RATE / ONE - 1)
#define FADE_TRAVEL     76    /* 64 samples of travel plus <12 from slew */

ZOIB_ASSERT(FADE * ONE + SLEW * FADE * (FADE - 1) / 2 <= FADE_TRAVEL * ONE &&
            (FADE & (FADE - 1)) == 0 && MAX_CLOSING <= FADE && ZOIA_BLOCK <= FADE,
            repitch_fade_travel);

ZOIB_ASSERT(FIR_FUTURE < YOUNG_TRIGGER - MAX_CLOSING - FADE_TRAVEL,
            repitch_fir_fits_ring_guard);


/* Playback and crossfade */

static inline void begin_fade(struct repitch *s, zq16_t step, zq16_t jump)
{
    CHECK(s->age >= (YOUNG_TRIGGER - MAX_CLOSING) * ONE);
    CHECK(s->age <= (s->old_trigger + 1) * ONE);

    /* Shorten the fade when catching the writer. Hold this stride even if
     * the CV reverses. At worst the outgoing head still has 128 - 31 - 76
     * samples of history, enough for the FIR's eight future taps. */
    unsigned stride = 1;

    while (-step > (int32_t)stride * ONE)
        stride <<= 1;

    CHECK(zf_abs(jump) >= s->lags.min * ONE && zf_abs(jump) <= s->lags.max * ONE);

    s->next = s->age + jump;
    s->stride = stride;
    s->remain = FADE;
}

static inline zq31_t play(struct repitch *s, zq16_t step)
{
    zq31_t output = read_head(s, s->age);
    s->age += step;

    if (!s->remain)
        return output;

    /* Q15 smoothstep: 3t² - 2t³, where t = elapsed / 64.
     * Scaling by 2^15 / 64³ leaves a final division by eight. */
    int elapsed = FADE - s->remain;
    int weight = (elapsed * elapsed * (3 * FADE - 2 * elapsed)) >> 3;

    if (weight)
        output = zf_blend_q15(output, read_head(s, s->next), weight);

    s->next += step;
    s->remain -= s->stride;

    if (!s->remain) {
        CHECK(s->next > YOUNG_TRIGGER * ONE && s->next < s->old_trigger * ONE);
        s->age = s->next;
    }

    return output;
}

static void repitch_process(zinst_t *inst)
{
    struct repitch *s = (repitch *)inst->state;
    const zq31_t *in = zmod_audio_in(inst, (int)Jack::AudioIn);
    zq31_t *out = zmod_audio_out(inst, (int)Jack::AudioOut);

    if (!s) {
        for (int i = 0; i < ZOIA_BLOCK; ++i)
            out[i] = 0;
        return;
    }

    unsigned lowest = lowest_note(inst->opt[(int)Option::LowestNote]);
    if (lowest != s->lowest)
        repitch_reset(s, lowest);

    zq16_t target = target_rate(zmod_control(inst, (int)Jack::Shift));
    CHECK(target >= ONE / 32 && target <= MAX_RATE);

    zq16_t jump = 0;

    for (int i = 0; i < ZOIA_BLOCK; ++i) {
        record(s, in[i]);

        /* Start slewing when playback begins, not during the initial silence. */
        if (s->filled > (unsigned)s->initial_delay)
            s->rate += zf_clamp(target - s->rate, -SLEW, SLEW);

        zq16_t step = ONE - s->rate;
        int young = s->age <= YOUNG_TRIGGER * ONE;

        if (!s->remain && (young || s->age >= s->old_trigger * ONE)) {
            /* Search at most once per block. Fast retriggers move the same way. */
            if (!jump)
                jump = splice(s, young ? Direction::Older : Direction::Newer);
            begin_fade(s, step, jump);
        }

        out[i] = play(s, step);
        s->write = (s->write + 1) & RING_MASK;
    }
}

static constexpr zmod_opt repitch_options[] = {
    [(int)Option::LowestNote] = {
        .name = "lowest note",
        .help = "Lowest expected fundamental; lower notes use longer delay and search.",
        ZMOD_VALUES(LOWEST_DEFAULT, "A0", "B0", "E1", "A1", "B1", "E2", "A2"),
    },
};

static constexpr zmod_jackdef repitch_jacks[] = {
    [(int)Jack::AudioIn] = ZMOD_AUDIO_IN(
        .name = "audio in",
        .help = "Mono input.",
    ),

    [(int)Jack::Shift] = ZMOD_CV_IN(
        .name = "shift",
        .help = "Center is unity; 0.1 CV/octave, +/- 5 octaves.",
    ),

    [(int)Jack::AudioOut] = ZMOD_AUDIO_OUT(
        .name = "audio out",
        .help = "Pitch shifted mono output.",
    ),
};

static constexpr zmod_spec repitch = {
    .fid = Fid::Repitch,
    .quality = Quality::Good,
    .name = "Repitch",
    .category = ModuleCategory::Effect,
    .help = "Waveform Similarity Overlap-Add pitch shifter",
    .options = repitch_options,
    .jacks = repitch_jacks,
    .metrics = {},
    .callbacks = {
        .init = repitch_init,
        .process = repitch_process,
    },
};

ZMOD_REGISTER(repitch);
