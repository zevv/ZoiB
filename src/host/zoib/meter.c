/* Smooth the display, never the overload detector. */
#include "meter.h"

static unsigned band(unsigned tenths)
{
    return (tenths >= 800) + (tenths >= 900);
}

int dsp_update(struct dsp_meter *m, const struct zoib_observation *o, int64_t now, int force)
{
    if (o->dsp_source == ZOIB_DSP_UNKNOWN) {
        int lost = m->reported.source != ZOIB_DSP_UNKNOWN;
        *m = (struct dsp_meter){0};
        return force || lost;
    }

    enum { SLICES = sizeof m->slots / sizeof *m->slots };
    unsigned slot = now / 100 % SLICES;
    struct dsp_reading *s = &m->slots[slot].sample;
    if (m->slots[slot].time / 100 != now / 100 || o->dsp_tenths > s->peak)
        s->peak = o->dsp_tenths;
    m->slots[slot].time = now;
    s->tenths = o->dsp_tenths;
    s->source = o->dsp_source;

    /* Use the upper middle sample so the reading retains its actual source.
     * A slice's maximum survives until its last sample expires. */
    struct dsp_reading sorted[SLICES];
    unsigned count = 0, peak = 0;
    for (unsigned i = 0; i < SLICES; ++i) {
        struct dsp_reading r = m->slots[i].sample;
        if (!r.source || now - m->slots[i].time >= 1000) continue;
        if (peak < r.peak) peak = r.peak;
        unsigned j = count++;
        while (j && sorted[j - 1].tenths > r.tenths) {
            sorted[j] = sorted[j - 1];
            --j;
        }
        sorted[j] = r;
    }
    struct dsp_reading next = sorted[count / 2];
    next.peak = peak;
    unsigned old = m->reported.tenths, n = next.tenths;
    int64_t elapsed = now - m->sent;
    if (!force && m->reported.source && band(peak) == band(m->reported.peak) &&
        elapsed < 2000 && (elapsed < 500 || (n < old + 10 && old < n + 10)))
        return 0;
    m->reported = next;
    m->sent = now;
    return 1;
}
