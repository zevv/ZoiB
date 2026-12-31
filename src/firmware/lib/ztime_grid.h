/* Shared Transport grid phase and crossing tracker. */
#ifndef ZTIME_GRID_H
#define ZTIME_GRID_H
#include "ztime_panel.h"

/* Saved note indices: 0 and 1 retain the original quarters/bars meanings. */
enum class Note : uint8_t { Quarter, Bar, Whole, Half, Eighth, Sixteenth, ThirtySecond };

#define ZTIME_NOTES "1/4", "bar", "1/1", "1/2", "1/8", "1/16", "1/32"

struct ztime_unit {
    uint32_t whole, tick, width;
};

struct ztime_grid_sample {
    enum ztime_status status;
    uint32_t phase, tick; /* tick within the underlying note, before multiplication */
    bool fire;
    bool lost;  /* the name or owner changed since the last matching block */
    bool reset; /* same owner, new reset or seek */
};

struct ztime_track {
    struct ztime_cursor cursor;
    struct ztime_block previous;
    uint32_t owner, phase, reset;
    uint16_t bpm;
    Note note;
    uint8_t mul, div, running, id;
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
static inline ztime_unit ztime_note_position(const ztime_position *p, Note note, unsigned span)
{
    uint32_t whole = p->quarter;
    unsigned tick = p->quarter_tick, width = ZTIME_QUARTER;
    if (note == Note::Bar)
        return {p->bar, p->bar_tick, ztime_bar_width(p->numerator, p->denom_shift)};
    if (note == Note::Whole || note == Note::Half) {
        unsigned shift = note == Note::Whole ? 2 : 1;
        tick += (whole & ((1u << shift) - 1u)) * ZTIME_QUARTER;
        whole >>= shift;
        width <<= shift;
    } else if (note >= Note::Eighth) {
        unsigned shift = (int)note - (int)Note::Eighth + 1, units = 0, i;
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
    return {whole, tick, width};
}

/* The first valid sample gives phase, but edges require adjacent samples
 * from the same owner, name and grid. Loss and reset compare with the last
 * matching block, adjacent or not. Call only on a new dispatch.
 * offset (Q31, one cycle full scale) shifts the returned phase. The track
 * keeps the raw phase and an edge applies the current offset to both
 * samples, so an offset change alone never fires. */
static inline struct ztime_grid_sample ztime_grid_read(struct ztime_track *t, unsigned id,
                                                      zoib_result rv, Note note, unsigned mul,
                                                      unsigned div, uint32_t offset,
                                                      ztime_sample &sample)
{
    const struct ztime_position *p = &sample.position;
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
    if (note > Note::ThirtySecond) {
        note = Note::Quarter;
    }
    ztime_unit unit = ztime_note_position(p, note, div);
    grid.tick = unit.tick;
    uint32_t raw = ztime_phase(unit.whole, unit.tick, unit.width, mul, div);
    grid.phase = (raw + offset) & 0x7fffffffu;
    bool same_owner = same_id && t->owner == sample.owner;
    bool adjacent = same_owner && ztime_equal(ztime_prev(sample.block), t->previous) &&
                    t->note == note && t->mul == mul && t->div == div;
    grid.lost = t->owner && !same_owner;
    grid.reset = t->owner && same_owner && p->reset != t->reset;
    if (p->running && adjacent) {
        /* <= 8 cycles per unit, unit >= 5625 ticks, advancing <= 350
         * ticks/block including tap and MIDI correction. Crossings stay
         * over two blocks apart even through a meter change; a phase
         * decrease detects exactly one crossing. */
        if (p->reset != t->reset || !t->running)
            grid.fire = !(p->quarter | p->quarter_tick) && !offset;
        else
            grid.fire = grid.phase < ((t->phase + offset) & 0x7fffffffu);
    }
    t->previous = sample.block;
    t->running = (uint8_t)p->running;
    t->reset = p->reset;
    t->note = note;
    t->mul = (uint8_t)mul;
    t->div = (uint8_t)div;
    t->phase = raw;
    t->bpm = p->bpm;
    t->owner = sample.owner;
    return grid;
}
#endif
