/* Pulse interval estimator. Time is measured in audio blocks, not CPU
 * cycles. The caller owns edge detection, pulse density and loss policy. */
#ifndef ZCLOCK_H
#define ZCLOCK_H
#include "ztypes.h"
#include "zdiv.h"

struct zclock_period {
    uint32_t samples[8];
    unsigned next, count, sum;
};

static inline void zclock_period_clear(struct zclock_period *p)
{
    p->count = p->sum = 0;
}

/* Intervals are positive and bounded by the caller's timeout. Average
 * durations, not reciprocal rates: block quantization cancels at the ends. */
static inline unsigned zclock_period_add(struct zclock_period *p, unsigned blocks)
{
    if (p->count == 8)
        p->sum -= p->samples[p->next];
    else
        ++p->count;
    p->samples[p->next] = blocks;
    p->next = (p->next + 1) & 7u;
    p->sum += blocks;
    return zudiv(p->sum << 8, p->count);
}
#endif
