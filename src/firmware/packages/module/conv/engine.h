/* Two-tier overlap-save. Per callback and tier: one 512-point FFT tile
 * and a strip of complex products. Give the cheaper columns more bins. */
#ifndef CONV_ENGINE_H
#define CONV_ENGINE_H

#include "kernels.h"
#include "ir.h"

enum {
    HEAD = 1024, TAIL = 8192, DELAY = 3*HEAD, CUT = 3*TAIL-DELAY,
    EARLY = CUT/HEAD, LATE = (ROOM_FRAMES-CUT+TAIL-1)/TAIL,
    PARTS = EARLY > LATE ? EARLY : LATE, TILE = 8*ZOIA_BLOCK, ZERO_EXP = -80,
    /* A row block and a column block together own this many positive bins. */
    PAIR_BINS = 2*ZOIA_BLOCK,
};
ZOIB_ASSERT(ZOIA_BLOCK == 64 && TILE*TILE % (2*TAIL) == 0, room_schedule);
ZOIB_ASSERT(HEAD % TILE == 0 && CUT % HEAD == 0 && CUT < (int)ROOM_FRAMES, room_split);

struct scratch {
    wide a[TILE];
    packed w[TILE];
};

/* Exponents e represent real values as mantissa * 2^e. */
struct tier {
    int b, lg, count, newest;
    int xe[PARTS], he[2][PARTS];
    int input_shift, pack_shift, product_exp, inverse_shift, output_shift;
    unsigned previous, current, peak, bound;
    uint16_t *reverse;
    wide *a, *forward[2], *out, *sums[2];
    packed *x;
    packed *h[2];
};

#define STORAGE(b, p) struct { \
    wide a[2*(b)], forward[2][(b)+1], out[2*(b)], sums[2][2*(b)]; \
    packed x[(p)*((b)+1)], h[2][(p)*((b)+1)]; \
    uint16_t reverse[2*(b)]; \
}
struct engine {
    struct scratch *fast;
    struct tier head, tail;
    STORAGE(HEAD, EARLY) early;
    STORAGE(TAIL, LATE) late;
    packed w[2*TAIL];
    int32_t input[4*TAIL];
    unsigned time, prepared;
};
#undef STORAGE

static int bits(unsigned x)
{
    int n = 0;
    while (x) { ++n; x >>= 1; }
    return n;
}

static unsigned magnitude(int x)
{
    return x < 0 ? 0u - (unsigned)x : (unsigned)x;
}

static void configure_tier(struct tier *d, int b, int count)
{
    d->b = b;
    d->lg = bits(b); /* log2(FFT length) */
    d->count = count;
    d->reverse[0] = 0;
    for (int k = 1; k < 2*b; ++k)
        d->reverse[k] = (d->reverse[k >> 1] >> 1) + (k & 1)*b;
    for (int j = 0; j < count; ++j)
        d->xe[j] = ZERO_EXP;
    d->product_exp = 2*ZERO_EXP;
}

static int16_t twiddle(unsigned phase)
{
    return zf_add(zmod_sine((uint16_t)phase), 32768) >> 16;
}

static void configure(struct engine *e, int frames)
{
#define BIND(s) (struct tier){ .a = (s).a, .forward = {(s).forward[0], (s).forward[1]}, \
    .sums = {(s).sums[0], (s).sums[1]}, \
    .out = (s).out, .x = (s).x, .h = {(s).h[0], (s).h[1]}, .reverse = (s).reverse }
    e->head = BIND(e->early);
    e->tail = BIND(e->late);
#undef BIND
    configure_tier(&e->head, HEAD, frames < CUT ? (frames+HEAD-1)/HEAD : EARLY);
    configure_tier(&e->tail, TAIL, frames > CUT ? (frames-CUT+TAIL-1)/TAIL : 0);
    for (int h = 1, step = 32768; h <= TAIL; h *= 2, step >>= 1)
        for (int k = 0; k < h; ++k)
            e->w[h+k] = (packed){twiddle(16384-k*step), twiddle(-k*step)};
    for (int k = 0; k < TILE; ++k) e->fast->w[k] = e->w[k];
}

static int positive(int x) { return x < 0 ? 0 : x; }

static void compress_spectrum(const wide *a, packed *dst, int n, int s)
{
    int half = (1 << s) >> 1;
    for (int k = 0; k < n; ++k) {
        int xr = (a[k].r + half) >> s;
        int xi = (a[k].i + half) >> s;
        dst[k] = (packed){xr > 32767 ? 32767 : xr, xi > 32767 ? 32767 : xi};
    }
}

/* Foreground: one zero-padded IR partition on one channel per call. */
static int prepare(struct engine *e, const struct room_ir *ir)
{
    if (!e->prepared) configure(e, ir->frames);
    int j = e->prepared >> 1, c = e->prepared & 1;
    int late = j >= e->head.count;
    struct tier *d = late ? &e->tail : &e->head;
    if (late) j -= e->head.count;
    int pos = (late ? CUT : 0) + j*d->b;
    int length = ir->frames-pos < d->b ? ir->frames-pos : d->b;
    const int32_t *src = ir->samples + 2*pos + c;
    /* The L1 norm bounds every stage of this zero-padded FFT. Using
     * length times the peak loses quiet taps next to a loud reflection.
     * This extra precision costs nothing in the audio callback. */
    uint64_t bound = 0;
    for (int k = 0; k < length; ++k)
        bound += magnitude(src[2*k]);
    int r = 0;
    while (bound > (1u << 29)) {
        bound >>= 1;
        ++r;
    }
    for (int k = 0; k < 2*d->b; ++k)
        d->a[d->reverse[k]] = (wide){k < length ? src[2*k] >> r : 0, 0};
    for (int h = 1; h <= d->b; h *= 2)
        butterflies(d->a, d->b, h, e->w);
    unsigned peak = 0;
    for (int k = 0; k <= d->b; ++k)
        peak |= magnitude(d->a[k].r) | magnitude(d->a[k].i);
    int s = positive(bits(peak)-15);
    compress_spectrum(d->a, d->h[c] + j*(d->b+1), d->b+1, s);
    d->he[c][j] = peak ? s+r+ir->shift-31 : ZERO_EXP;
    return ++e->prepared == 2u*(e->head.count + e->tail.count);
}

/* First nine stages are independent rows. Gather directly into L1 in
 * bit-reversed order; write the row once, not once per butterfly stage. */
static void rows(struct engine *e, struct tier *d, int k, int inverse, unsigned t)
{
    wide *a = e->fast->a;
    const uint16_t *rev = d->reverse + k;
    if (inverse) {
        const wide *y = d->sums[((t >> (d->lg-1)) & 1)^1];
        int s = d->inverse_shift;
        for (int j = 0; j < TILE; ++j) {
            wide v = y[rev[j]];
            a[j] = (wide){v.r >> s, v.i >> s};
        }
    } else {
        unsigned start = t - 2*d->b;
        for (int j = 0; j < TILE; ++j)
            a[j] = (wide){e->input[(start+rev[j]) & (4*TAIL-1)] >> d->input_shift, 0};
    }
    for (int h = 1; h < TILE; h *= 2) butterflies(a, TILE/2, h, e->fast->w);
    for (int j = 0; j < TILE; ++j) d->a[k+j] = a[j];
}

/* Remaining stages work down columns, in strips wide enough for a cache
 * line. Only retain positive frequencies or the valid overlap-save half. */
static void columns(struct engine *e, struct tier *d, int index, int inverse, unsigned t)
{
    int rows = 2*d->b/TILE, width = (TILE*TILE) >> d->lg, offset = index*width;
    wide *a = e->fast->a;
    for (int i = 0; i < rows; ++i)
        for (int j = 0; j < width; ++j)
            a[i*width+j] = d->a[i*TILE+offset+j];
    for (int h = 1; h < rows; h *= 2)
        for (int i = 0; i < rows; i += 2*h)
            for (int j = 0; j < h; ++j)
                span(a+(i+j)*width, a+(i+j+h)*width, e->w+(h+j)*TILE+offset, width);
    if (inverse) {
        int s = d->output_shift;
        wide *out = d->out + ((t+d->b) & (2*d->b-1));
        for (int i = 0; i < rows/2; ++i)
            for (int j = 0; j < width; ++j) {
                wide v = a[TILE/2+i*width+j];
                out[i*TILE+offset+j] = (wide){zf_shl(v.r,s), zf_shl(-v.i,s)};
            }
    } else {
        wide *forward = d->forward[(t >> (d->lg-1)) & 1];
        unsigned peak = d->peak;
        for (int i = 0; i < rows/2; ++i)
            for (int j = 0; j < width; ++j) {
                wide v = a[i*width+j];
                forward[i*TILE+offset+j] = v;
                peak |= magnitude(v.r) | magnitude(v.i);
            }
        if (!offset) {
            forward[d->b] = a[TILE/2];
            peak |= magnitude(a[TILE/2].r);
        }
        d->peak = peak;
    }
}

/* Latch previous job's inverse scaling, then start a full hop of MACs.
 * Compress X incrementally just before its first use. */
static void rotate(struct tier *d)
{
    d->inverse_shift = positive(bits(d->bound+2*d->b+2) + d->lg + 1 - 30);
    int s = d->product_exp + d->inverse_shift - d->lg + 31;
    d->output_shift = s < -31 ? -31 : s > 31 ? 31 : s;
    int i = d->newest = d->newest ? d->newest-1 : d->count-1;
    d->pack_shift = positive(bits(d->peak)-15);
    d->xe[i] = d->peak ? d->pack_shift + d->input_shift - 31 : ZERO_EXP;
    int max_exp = 2*ZERO_EXP;
    for (int j = 0; j < d->count; ++j) {
        for (int c = 0; c < 2; ++c) {
            int exp = d->xe[i] + d->he[c][j];
            if (exp > max_exp) max_exp = exp;
        }
        if (++i == d->count) i = 0;
    }
    d->product_exp = max_exp + bits(d->count-1) + 1;
    d->bound = 0;
}

static void products(struct engine *e, struct tier *d, int k, int n, int bank)
{
    wide *y = d->sums[bank];
    if (k+n == d->b) ++n; /* Nyquist */
    wide *l = e->fast->a, *r = l+PAIR_BINS;
    for (int j = 0; j < n; ++j) l[j] = r[j] = (wide){0,0};
    int i = d->newest;
    compress_spectrum(d->forward[bank]+k, d->x+i*(d->b+1)+k, n, d->pack_shift);
    for (int j = 0; j < d->count; ++j) {
        const packed *x = d->x + i*(d->b+1) + k;
        int offset = j*(d->b+1) + k, s = d->product_exp - d->xe[i];
        int sl = s - d->he[0][j], sr = s - d->he[1][j];
        if (sl < 31) accumulate(l, x, d->h[0]+offset, sl, n);
        if (sr < 31) accumulate(r, x, d->h[1]+offset, sr, n);
        if (++i == d->count) i = 0;
    }
    unsigned bound = d->bound;
    for (int j = 0; j < n; ++j) {
        bound += (magnitude(l[j].r) + magnitude(l[j].i)) >> d->lg;
        bound += (magnitude(r[j].r) + magnitude(r[j].i)) >> d->lg;
        y[k+j] = (wide){l[j].r-r[j].i, -l[j].i-r[j].r};
        if (k+j && k+j < d->b)
            y[2*d->b-k-j] = (wide){l[j].r+r[j].i, l[j].i-r[j].r};
    }
    d->bound = bound;
}

/* Each hop: forward rows, forward columns, inverse rows, inverse columns.
 * Products run from this hop's midpoint to the next midpoint. Therefore
 * inverse rows consume the previous bank, and emit the hop after next. */
static void job(struct engine *e, struct tier *d, unsigned peak)
{
    unsigned t = e->time & ~(d->b-1u);
    int p = (e->time-t)/ZOIA_BLOCK, quarter = 2*d->b/TILE;
    if (!p) {
        d->input_shift = positive(bits(d->previous|d->current) + d->lg - 30);
        d->previous = d->current;
        d->current = d->peak = 0;
    }
    d->current |= peak;
    int inv = p >= 2*quarter;
    if (p == 2*quarter) rotate(d);
    if (d->product_exp != 2*ZERO_EXP) {
        int bank = ((t >> (d->lg-1)) & 1) ^ !inv;
        int bins = d->b == HEAD ? 48 : 32;
        int k = inv ? 0 : d->b/2;
        if (p & quarter) {
            k += quarter*bins;
            bins = PAIR_BINS-bins;
        }
        products(e, d, k + (p & (quarter-1))*bins, bins, bank);
    }
    int index = p & (quarter-1);
    if (p & quarter) columns(e, d, index, inv, t);
    else rows(e, d, index*TILE, inv, t);
}

static void render(struct engine *e, const int32_t *in, int32_t *left, int32_t *right)
{
    unsigned t = e->time, peak = 0;
    for (int k = 0; k < ZOIA_BLOCK; ++k) {
        e->input[(t+k) & (4*TAIL-1)] = in[k];
        peak |= in[k] ^ (in[k] >> 31);
        wide h = e->early.out[(t+k) & (2*HEAD-1)];
        wide a = e->late.out[(t+k) & (2*TAIL-1)];
        left[k] = zf_add(h.r, a.r);
        right[k] = zf_add(h.i, a.i);
    }
    job(e, &e->head, peak);
    if (e->tail.count) job(e, &e->tail, peak);
    e->time += ZOIA_BLOCK;
}
#endif
