/* Sync LFO grid phase and crossing tracker. */
#ifndef ZTIME_GRID_H
#define ZTIME_GRID_H
#include "ztime_panel.h"

enum ztime_grid_option { ZTIME_NOTE_OPT, ZTIME_MUL_OPT, ZTIME_DIV_OPT, ZTIME_WAVE_OPT, ZTIME_ID_OPT };
enum ztime_wave { ZTIME_SAW, ZTIME_TRIANGLE, ZTIME_SQUARE, ZTIME_TRIGGER, ZTIME_SINE };
/* Saved note indices: 0 and 1 retain the original quarters/bars meanings. */
enum ztime_note { ZTIME_4TH, ZTIME_BAR, ZTIME_WHOLE, ZTIME_HALF, ZTIME_8TH, ZTIME_16TH, ZTIME_32ND };

struct ztime_grid_sample {
    enum ztime_status status;
    uint32_t phase;
    int fire;
};

struct ztime_track {
    struct ztime_cursor cursor;
    struct ztime_block previous;
    uint32_t owner, phase, reset;
    uint16_t bpm;
    uint8_t note, mul, div, running, id;
    enum ztime_status status;
    zoib_result result;
};

/* Remainder of a 32-bit ordinal by 1..8, without the target div helper. */
static inline unsigned ztime_small_mod(uint32_t value, unsigned divisor)
{
    unsigned r = 0, i;
    if (value < divisor)
        return value;
    if (!(divisor & (divisor - 1)))
        return value & (divisor - 1);
    for (i = 0; i < 32; ++i) {
        r = (r << 1) | (value >> 31);
        value <<= 1;
        if (r >= divisor)
            r -= divisor;
    }
    return r;
}

/* Position in units is whole + tick/width. Use whole modulo span before
 * scaling. Every metered bar occupies one bar unit, joined continuously to
 * the next at its actual downbeat. Return floor(phase * 2^31). */
static inline uint32_t ztime_phase(uint32_t whole, unsigned tick, unsigned width,
                                   unsigned cycles, unsigned span)
{
    unsigned n = (ztime_small_mod(whole, span) * width + tick) * cycles;
    unsigned d = width * span;
    unsigned i;
    uint32_t phase = 0;
    for (i = 0; i < cycles - 1 && n >= d; ++i)
        n -= d;
    for (i = 0; i < 31; ++i) {
        n <<= 1;
        phase <<= 1;
        if (n >= d) {
            n -= d;
            ++phase;
        }
    }
    return phase;
}

/* Split the quarter axis into exact note units. For short notes reduce the
 * quarter ordinal before multiplying it, and split its tick exactly (45000
 * is divisible by 8). For long notes keep the low ordinal bits in the tick.
 * Bar uses its own ordinal and current meter, not a whole note. */
static inline uint32_t ztime_note_phase(const struct ztime_position *p, unsigned note,
                                        unsigned cycles, unsigned span)
{
    uint32_t whole = p->quarter;
    unsigned tick = p->quarter_tick, width = ZTIME_QUARTER;
    if (note == ZTIME_BAR)
        return ztime_phase(p->bar, p->bar_tick, ztime_bar_width(p->numerator, p->denom_shift), cycles, span);
    if (note == ZTIME_WHOLE || note == ZTIME_HALF) {
        unsigned shift = note == ZTIME_WHOLE ? 2 : 1;
        tick += (whole & ((1u << shift) - 1u)) * ZTIME_QUARTER;
        whole >>= shift;
        width <<= shift;
    } else if (note >= ZTIME_8TH) {
        unsigned shift = note - ZTIME_8TH + 1, units = 0, i;
        for (i = 0; i < shift; ++i) {
            width >>= 1;
            units <<= 1;
            if (tick >= width) {
                tick -= width;
                ++units;
            }
        }
        whole = (ztime_small_mod(whole, span) << shift) + units;
        while (whole >= span)
            whole -= span;
    }
    return ztime_phase(whole, tick, width, cycles, span);
}

/* The first valid sample gives phase, but edges require adjacent samples
 * from the same owner, name and grid. Call only on a new dispatch. */
static inline struct ztime_grid_sample ztime_grid_read(struct ztime_track *t, unsigned id,
                                                      zoib_result rv, const uint8_t *opts)
{
    struct ztime_sample sample;
    const struct ztime_position *p = &sample.position;
    unsigned note = opts[ZTIME_NOTE_OPT];
    unsigned mul = (opts[ZTIME_MUL_OPT] & 7u) + 1, div = (opts[ZTIME_DIV_OPT] & 7u) + 1;
    struct ztime_grid_sample grid = { .status = ZTIME_NONE };
    int same_id = t->id == id;
    if (rv == ZOIB_OK) {
        rv = zmod_time_read(id, &grid.status, &sample);
    }
    t->id = id;
    t->result = rv;
    t->status = grid.status;
    if (rv != ZOIB_OK || grid.status != ZTIME_MATCH) {
        t->owner = 0;
        return grid;
    }
    if (note > ZTIME_32ND) {
        note = ZTIME_4TH;
    }
    grid.phase = ztime_note_phase(p, note, mul, div);
    if (p->running && same_id && t->owner == sample.owner &&
        ztime_equal(ztime_prev(sample.block), t->previous) &&
        t->note == note && t->mul == mul && t->div == div) {
        /* <= 8 cycles per unit, unit >= 5625 ticks, advancing <= 350
         * ticks/block including tap and MIDI correction. Crossings stay
         * over two blocks apart even through a meter change; a phase
         * decrease detects exactly one crossing. */
        if (p->reset != t->reset || !t->running)
            grid.fire = !(p->quarter | p->quarter_tick);
        else
            grid.fire = grid.phase < t->phase;
    }
    t->previous = sample.block;
    t->running = (uint8_t)p->running;
    t->reset = p->reset;
    t->note = (uint8_t)note;
    t->mul = (uint8_t)mul;
    t->div = (uint8_t)div;
    t->phase = grid.phase;
    t->bpm = p->bpm;
    t->owner = sample.owner;
    return grid;
}
#endif
