/* Panel-only repitch knob editing. No quantization of CV, patch load, or DSP. */
#ifndef REPITCH_STEPS_H
#define REPITCH_STEPS_H

#include "zfix.h"

constexpr int REPITCH_KNOB_CENTER  = 32768;
constexpr int REPITCH_KNOB_MAX     = 65535;
constexpr int REPITCH_CENTS_PER_ST = 100;
constexpr int REPITCH_CENTS_LIMIT  = 60 * REPITCH_CENTS_PER_ST;

static inline uint16_t repitch_step_knob(uint16_t knob, int detents, int fine)
{
    constexpr int SPAN    = 2 * REPITCH_KNOB_CENTER;
    constexpr int RANGE   = 2 * REPITCH_CENTS_LIMIT;
    constexpr int DIVISOR = RANGE / 8;
    constexpr int RECIP   = ((1ull << 40) + DIVISOR - 1) / DIVISOR;

    if (!detents)
        return knob;

    /* Saturate oversized counts before the multiply. The panel itself
     * delivers at most a signed byte of physical detents per event. */
    if (detents >= RANGE)
        return REPITCH_KNOB_MAX;
    if (detents <= -RANGE)
        return 0;

    /* Round the stored knob to cents, independent of incoming CV. */
    int delta = (int)knob - REPITCH_KNOB_CENTER;
    unsigned magnitude = zf_abs(delta);
    int cents = (int)((magnitude * RANGE + SPAN / 2) / SPAN);

    if (delta < 0)
        cents = -cents;

    cents += detents * (fine ? 1 : REPITCH_CENTS_PER_ST);

    if (cents >= REPITCH_CENTS_LIMIT)
        return REPITCH_KNOB_MAX;
    if (cents <= -REPITCH_CENTS_LIMIT)
        return 0;

    /* Map the new target back to the nearest knob word. Rounding each
     * detent separately would accumulate error over a long turn.
     *
     * Reduce 65536/12000 to 8192/1500. For numerators below 50,000,000
     * the Q40 reciprocal overshoots by less than 1/1500 in the quotient,
     * so truncation gives the exact integer division. */
    int32_t numerator = zf_abs(cents) * (SPAN / 8) + DIVISOR / 2;
    int32_t hi;
    uint32_t lo;

    zf_mul64(numerator, RECIP, &hi, &lo);
    int offset = hi >> 8;

    return REPITCH_KNOB_CENTER + (cents < 0 ? -offset : offset);
}

#endif
