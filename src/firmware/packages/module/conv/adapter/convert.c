/* Foreground PCM -> stereo IR. Conversion never runs in the audio IRQ. */
#include "wav.h"
#include "zoia.h"
#include "zdiv.h"
#include "zmod_io.h"

enum { MAX_UP = 160, MAX_DECIMATION = 4, LOBES = 24, RING = 256 };
ZOIB_ASSERT(!(RING & (RING-1)) && RING >= 2*LOBES*MAX_DECIMATION, wav_history);

struct wav_converter {
    struct wav_pcm src;
    unsigned radius, scale, coefficients;
    unsigned loaded, pos, phase, produced;
    int32_t gain;
    int32_t kernel[LOBES*MAX_UP+1];
    int32_t history[RING][2];
    int32_t pcm[];
};

zoib_result wav_decode(const void *data, unsigned bytes, struct room_wav *wav)
{
    struct wav_pcm src;
    zoib_result result = wav_parse(data, bytes, &src);
    if (result != ZOIB_OK) return result;
    unsigned up = src.up, down = src.down;
    if (up == down && src.width == 4 && src.channels == 2 && !((uintptr_t)src.data & 3)) {
        wav->ir = (struct room_ir){(const int32_t *)src.data, src.frames, 0};
        return ZOIB_OK;
    }
    /* The only reductions are by 2 and 4. Bound both the phase table and
     * the history explicitly if the parser gains another rate. */
    if (up > MAX_UP || (down > up && (up != 1 || (down != 2 && down != 4))))
        return ZOIB_ENOTSUP;
    unsigned out = zudiv(src.frames*up + down-1, down);
    struct wav_converter *c = fw_alloc(ZALLOC_SDRAM, sizeof *c + out*8);
    if (!c) return ZOIB_ENOMEM;
    /* fw_alloc zeros the phase, history and progress counters. */
    c->src = src;
    wav->converter = c;
    wav->ir.frames = out;
    if (up == down) return ZOIB_OK;

    /* These are filter coefficients, not an audio waveform. Preserve the
     * passband gain by multiplying the interpolated signal by down/up.
     * For decimation the low-pass already divides by down. Restore that
     * power of two in the FFT exponent, not by clipping the PCM. */
    unsigned decimation_bits = down > up ? (down == 4 ? 2 : 1) : 0;
    c->scale = up > down ? up : down;
    c->radius = LOBES << decimation_bits;
    c->gain = decimation_bits ? (1u << 31) >> decimation_bits : zudiv(down << 24, up) << 7;
    wav->ir.shift = 2 + decimation_bits;
    return ZOIB_OK;
}

void wav_release(struct room_wav *wav)
{
    if (wav->converter) fw_free(wav->converter);
    *wav = (struct room_wav){0};
}

static int32_t sample(const uint8_t *p, unsigned width)
{
    if (width == 1) return (int32_t)((unsigned)(p[0] ^ 128) << 24);
    unsigned x = 0;
    for (unsigned j = 0; j < width; ++j) x = (x >> 8) | (unsigned)p[j] << 24;
    return (int32_t)x;
}

static void unpack(struct wav_pcm *src, int32_t *pair)
{
    pair[0] = sample(src->data, src->width);
    pair[1] = src->channels == 1 ? pair[0] : sample(src->data + src->width, src->width);
    src->data += src->width * src->channels;
}

/* Symmetric Blackman-windowed sinc, Q30. Interpolate the sine table near
 * zero, where division magnifies error. The window spans 24 zero crossings. */
static int32_t coefficient(unsigned i, unsigned scale, int32_t gain)
{
    int32_t sinc = 1 << 30;
    if (i) {
        unsigned whole = zudiv(i, scale);
        unsigned phase = zudiv((i - whole*scale) << 24, scale);
        unsigned k = phase >> 9;
        int32_t s = zf_blend_q15(zmod_sine(k), zmod_sine(k+1), (phase & 511) << 6);
        sinc = zudiv(zf_mul_trn(s, 341782638), i) * scale; /* 1/(2*pi) */
        if (whole & 1) sinc = -sinc;
    }
    unsigned w = zudiv(i << 15, LOBES*scale);
    int32_t window = 450971566 + (zmod_sine(16384+w) >> 2) +
                     zf_mul_trn(zmod_sine(16384+2*w), 85899346); /* .42 + .5 cos + .08 cos(2x) */
    return zf_mul_rnd(zf_mul_rnd(sinc, window)*2, gain);
}

static int32_t channel(const struct wav_converter *c, int side, unsigned first, unsigned end)
{
    /* Q31 * Q30, rounded high word (Q29). The two extra bits cover sinc
     * overshoot; ir.shift restores them once at partition preparation. */
    int32_t hi = 0;
    uint32_t lo = 1u << 31;
    int distance = (c->pos-first)*c->src.up + c->phase;
    for (unsigned j = first; j < end; ++j, distance -= (int)c->src.up) {
        int32_t h;
        uint32_t l;
        int32_t tap = c->kernel[distance < 0 ? -distance : distance];
        zf_mul64(c->history[j & (RING-1)][side], tap, &h, &l);
        lo += l;
        hi += h + (lo < l);
    }
    return hi;
}

int wav_step(struct room_wav *wav)
{
    struct wav_converter *c = wav->converter;
    if (wav->ir.samples) return 1;
    if (c->radius && c->coefficients <= LOBES*c->scale) {
        for (int j = 0; j < 128 && c->coefficients <= LOBES*c->scale; ++j) {
            unsigned i = c->coefficients++;
            c->kernel[i] = coefficient(i, c->scale, c->gain);
        }
        return 0;
    }
    /* Same tap budget per dispatch even at 192 kHz. */
    unsigned budget = c->radius ? 128u >> (wav->ir.shift-2) : 2048;
    while (budget-- && c->produced < (unsigned)wav->ir.frames) {
        int32_t *out = c->pcm + 2*c->produced++;
        if (!c->radius) {
            unpack(&c->src, out);
            continue;
        }
        unsigned first = c->pos >= c->radius ? c->pos - c->radius + 1 : 0;
        unsigned end = c->pos + c->radius;
        if (end > c->src.frames) end = c->src.frames;
        for (; c->loaded < end; ++c->loaded) unpack(&c->src, c->history[c->loaded & (RING-1)]);
        out[0] = channel(c, 0, first, end);
        out[1] = c->src.channels == 1 ? out[0] : channel(c, 1, first, end);
        c->phase += c->src.down;
        while (c->phase >= c->src.up) {
            c->phase -= c->src.up;
            ++c->pos;
        }
    }
    if (c->produced != (unsigned)wav->ir.frames) return 0;
    c->src.data = 0;
    wav->ir.samples = c->pcm;
    return 1;
}
