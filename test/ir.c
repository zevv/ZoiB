/* IR cooker: synthetic WAV images through zoib_ir_cook, results checked
 * with the same header and CRC code as the module.
 * cc -std=c11 -O2 -Isrc/shared -Isrc/host/libzoib/include test/ir.c \
 *   src/host/libzoib/ir.c -lm -o /tmp/ir-test && /tmp/ir-test
 */
#include "zoib.h"
#include "zir.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double pi = 3.14159265358979323846;
static uint8_t wav[24 * 1024 * 1024];
static int32_t file[(ZOIB_IR_FILE_LIMIT + 3) / 4];
static struct zir_file *const zir = (struct zir_file *)file;

/* Uniform in [-1, 1), fixed seed. */
static uint64_t seed = 1;
static double noise(void)
{
    seed = seed * 6364136223846793005u + 1442695040888963407u;
    return (int64_t)seed / 0x1p63;
}

static void put(uint8_t *p, uint32_t v, int n)
{
    for (int i = 0; i < n; ++i) p[i] = (uint8_t)(v >> 8*i);
}

/* tag 1 PCM, 3 float, 0xfffe extensible PCM. f(t, channel) is in [-1, 1). */
static size_t build(unsigned tag, unsigned bits, unsigned channels, unsigned rate,
                    unsigned frames, double (*f)(double, unsigned))
{
    unsigned width = bits / 8, align = channels * width, fmt = tag == 0xfffe ? 40 : 16;
    size_t data = (size_t)frames * align, size = 20 + fmt + 8 + data;
    assert(size <= sizeof wav);
    uint8_t *p = wav;
    memcpy(p, "RIFF", 4); put(p + 4, (uint32_t)size - 8, 4); memcpy(p + 8, "WAVEfmt ", 8);
    put(p + 16, fmt, 4);
    put(p + 20, tag, 2); put(p + 22, channels, 2); put(p + 24, rate, 4);
    put(p + 28, rate * align, 4); put(p + 32, align, 2); put(p + 34, bits, 2);
    if (tag == 0xfffe) {
        static const uint8_t guid[16] = {1,0,0,0,0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71};
        put(p + 36, 22, 2); put(p + 38, bits, 2); put(p + 40, 3, 4);
        memcpy(p + 44, guid, 16);
    }
    p += 20 + fmt;
    memcpy(p, "data", 4); put(p + 4, (uint32_t)data, 4);
    p += 8;
    for (unsigned n = 0; n < frames; ++n)
        for (unsigned c = 0; c < channels; ++c, p += width) {
            double v = f((double)n / rate, c);
            if (tag == 3) {
                float x = (float)v;
                uint32_t u;
                memcpy(&u, &x, 4);
                put(p, u, 4);
            } else {
                double s = nearbyint(v * ldexp(1, bits - 1));
                put(p, (uint32_t)(int32_t)fmin(s, ldexp(1, bits - 1) - 1), width);
            }
        }
    return size;
}

static double tap(unsigned n, unsigned c) { return ldexp(zir->taps[2*n + c], zir->shift - 31); }

/* Plain energy of the result, sqrt of the channel mean, in dB. */
static double energy(unsigned frames)
{
    double sum = 0;
    for (unsigned n = 0; n < frames; ++n) sum += tap(n, 0) * tap(n, 0) + tap(n, 1) * tap(n, 1);
    return 10 * log10(sum / 2);
}

/* Every result passes the module's check. */
static zoib_result cook(size_t size, struct zoib_ir_info *info)
{
    struct zoib_blob blob = { wav, size };
    size_t out = 0;
    zoib_result rc = zoib_ir_cook(&blob, file, sizeof file, &out, info);
    if (rc != ZOIB_OK) return rc;
    assert(zir_check(zir, (unsigned)out) == ZOIB_OK);
    assert(out == sizeof *zir + 8u * info->length && zir->frames == (int)info->length);
    return rc;
}

static double tone(double t, unsigned c) { return (c & 1 ? 0.25 : 0.5) * sin(2 * pi * 1000 * t); }

/* Amplitude and phase of 1 kHz over 480 frames (ten cycles) from start. */
static double probe(unsigned start, unsigned c, double *phase)
{
    double re = 0, im = 0;
    for (unsigned n = start; n < start + 480; ++n) {
        re += tap(n, c) * cos(2 * pi * n / 48);
        im += tap(n, c) * sin(2 * pi * n / 48);
    }
    *phase = atan2(re, im);
    return 2 * hypot(re, im) / 480;
}

/* Rate conversion keeps frequency and filter gain: before normalization the
 * amplitude is A * rate/48000, so the result is that times the reported gain. */
static void rates(void)
{
    static const struct { unsigned tag, bits, rate; } cases[] = {
        {1, 16, 8000}, {1, 24, 44100}, {1, 32, 48000}, {3, 32, 96000}, {0xfffe, 24, 192000}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        struct zoib_ir_info info;
        size_t size = build(cases[i].tag, cases[i].bits, 2, cases[i].rate, cases[i].rate, tone);
        assert(cook(size, &info) == ZOIB_OK);
        assert(info.rate == cases[i].rate && info.channels == 2 && info.frames == cases[i].rate);
        assert(info.length == ZIR_RATE && !info.knee && !info.cut);
        double gain = cases[i].rate / 48000.0 * pow(10, info.gain / 20), p0, p1;
        for (unsigned c = 0; c < 2; ++c) {
            double a = probe(12000, c, &p0), b = probe(36000, c, &p1);
            double want = (c ? 0.25 : 0.5) * gain;
            assert(fabs(20 * log10(a / want)) < 0.05 && fabs(20 * log10(b / want)) < 0.05);
            /* 24000 frames are exactly 24000 cycles of 1 kHz at 48 kHz. */
            assert(fabs(remainder(p1 - p0, 2 * pi)) < 1e-3);
        }
        printf("rate %6u: level %.4f dB, gain %.2f dB, shift %d\n", cases[i].rate,
               20 * log10(probe(24000, 0, &p0) / (0.5 * gain)), info.gain, zir->shift);
    }
}

static double rt60 = 1, level = 0, start = 0.5;
/* Noise from start decaying 60 dB in rt60 seconds over a flat floor at level dB. */
static double decay(double t, unsigned c)
{
    (void)c;
    double v = start * noise() * pow(10, -3 * t / rt60);
    return level ? v + start * noise() * pow(10, level / 20) : v;
}

static double silence(double t, unsigned c) { (void)t; (void)c; return 0; }

static double pulse(double t, unsigned c) { return t < 0.01 ? (c ? -0.3 : 0.6) * cos(2 * pi * 100 * t) : 0; }

static void formats(void)
{
    static const struct { unsigned tag, bits; } kinds[] = {{1, 16}, {1, 24}, {1, 32}, {3, 32}, {0xfffe, 24}};
    for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; ++i)
        for (unsigned channels = 1; channels <= 4; ++channels) {
            struct zoib_ir_info info;
            size_t size = build(kinds[i].tag, kinds[i].bits, channels, 48000, 24000, pulse);
            assert(cook(size, &info) == ZOIB_OK && info.channels == channels && info.length == 24000);
            double gain = pow(10, info.gain / 20);
            for (unsigned n = 0; n < 480; ++n) {
                double want = 0.6 * cos(2 * pi * 100 * n / 48000.0) * gain;
                assert(fabs(tap(n, 0) - want) < 1e-4 * gain);
                assert(channels == 1 ? zir->taps[2*n] == zir->taps[2*n+1] : fabs(tap(n, 1) + want / 2) < 1e-4 * gain);
            }
            assert(abs(zir->taps[0]) >= 1 << 30); /* range used */
        }
    /* Unsupported or malformed input. */
    struct zoib_ir_info info;
    size_t size = build(1, 16, 2, 48000, 4800, silence);
    assert(cook(size, &info) == ZOIB_ENOTSUP);
    size = build(1, 16, 2, 48000, 4800, pulse);
    assert(cook(size - 1, &info) == ZOIB_EBADMSG);
    wav[34] = 8;
    wav[32] = 2;
    assert(cook(size, &info) == ZOIB_ENOTSUP); /* 8 bit */
    size = build(1, 16, 2, 7000, 4800, pulse);
    assert(cook(size, &info) == ZOIB_ENOTSUP);
    size = build(1, 16, 2, 48000, 4800, pulse);
    memcpy(wav + 8, "WAVX", 4);
    assert(cook(size, &info) == ZOIB_EBADMSG);
    size = build(3, 32, 1, 48000, 4800, pulse);
    memset(wav + 44, 0xff, 4); /* NaN */
    assert(cook(size, &info) == ZOIB_EBADMSG);
    /* The module's check catches a damaged file. */
    size = build(1, 16, 2, 48000, 4800, pulse);
    assert(cook(size, &info) == ZOIB_OK);
    unsigned bytes = sizeof *zir + 8u * info.length;
    zir->taps[100] ^= 1;
    assert(zir_check(zir, bytes) == ZOIB_EINTEGRITY);
    zir->taps[100] ^= 1;
    zir->shift = ZIR_SHIFT + 1;
    assert(zir_check(zir, bytes) == ZOIB_EBADMSG);
    puts("formats: ok");
}

static void floors(void)
{
    struct zoib_ir_info info;
    /* Decay meets a -50 dB floor at 50/60 s. Cut there, with a fade. */
    rt60 = 1, level = -50;
    assert(cook(build(3, 32, 2, 48000, 3 * 48000, decay), &info) == ZOIB_OK);
    printf("floor: knee %.3f s, floor %.1f dB, cut %d\n", info.knee / 48000.0, info.floor, info.cut);
    assert(info.cut && info.length == info.knee && fabs(info.knee / 48000.0 - 50 / 60.0) < 0.1);
    assert(fabs(info.floor + 50) < 3 && !zir->taps[2*info.length-2] && !zir->taps[2*info.length-1]);
    /* The same at 44.1 kHz, 24 bit. */
    assert(cook(build(1, 24, 2, 44100, 3 * 44100, decay), &info) == ZOIB_OK);
    assert(info.cut && fabs(info.knee / 48000.0 - 50 / 60.0) < 0.1);
    /* Clean decays to -90 and -180 dB: no floor. */
    level = 0;
    for (rt60 = 1; rt60 <= 2; ++rt60) {
        assert(cook(build(3, 32, 2, 48000, 3 * 48000, decay), &info) == ZOIB_OK);
        assert(!info.knee && !info.cut && info.length == 3 * 48000);
    }
    /* 6 s decay: limited to 4 s with a fade, no floor. */
    rt60 = 6;
    assert(cook(build(3, 32, 2, 48000, 6 * 48000, decay), &info) == ZOIB_OK);
    assert(!info.knee && !info.cut && info.length == ZIR_FRAMES && info.frames == 6 * 48000);
    assert(!zir->taps[2*ZIR_FRAMES-2] && !zir->taps[2*ZIR_FRAMES-1]);
    /* Ends in digital silence: no floor. */
    rt60 = 0.5;
    assert(cook(build(1, 16, 1, 48000, 4 * 48000, decay), &info) == ZOIB_OK);
    assert(!info.knee && info.length == ZIR_FRAMES);
    puts("floors: ok");
}

/* Same shape 40 dB apart at the source: same result, gains 40 dB apart. */
static void levels(void)
{
    struct zoib_ir_info loud, quiet;
    rt60 = 1, level = 0, start = 0.5, seed = 7;
    assert(cook(build(3, 32, 2, 48000, 48000, decay), &loud) == ZOIB_OK);
    double e = energy(loud.length);
    start = 0.005, seed = 7;
    assert(cook(build(3, 32, 2, 48000, 48000, decay), &quiet) == ZOIB_OK);
    assert(fabs(energy(quiet.length) - e) < 0.01 && fabs(quiet.gain - loud.gain - 40) < 0.01);
    start = 0.5;
    puts("levels: ok");
}

/* A unit impulse has unity loudness gain: nothing applied. */
static double impulse(double t, unsigned c) { (void)c; return t == 0 ? 1 : 0; }

/* One-pole low-pass at about 300 Hz against high-pass at about 3 kHz. The
 * source level drops out with the scaling, so compare the plain energy of
 * the results. The pink reference weighs the bass more than K-weighting
 * cuts it, so the dark IR is louder per plain energy and ends with less. */
static int bright;
static double tilt(double t, unsigned c)
{
    static double state[2];
    double k = bright ? 0.675 : 0.0385, v = noise();
    if (t == 0) state[c & 1] = 0;
    state[c & 1] += k * (v - state[c & 1]);
    v = bright ? v - state[c & 1] : state[c & 1];
    return 0.5 * v * pow(10, -3 * t);
}

static void loudness(void)
{
    struct zoib_ir_info info;
    assert(cook(build(3, 32, 1, 48000, 4800, impulse), &info) == ZOIB_OK);
    assert(fabs(info.gain) < 0.01 && tap(0, 0) == 1 && tap(0, 1) == 1);
    double e[2];
    for (bright = 0; bright < 2; ++bright) {
        assert(cook(build(3, 32, 2, 48000, 48000, tilt), &info) == ZOIB_OK);
        e[bright] = energy(info.length);
    }
    printf("loudness: dark %.2f dB, bright %.2f dB plain energy\n", e[0], e[1]);
    assert(e[0] < e[1] - 3);
}

int main(void)
{
    rates();
    formats();
    floors();
    levels();
    loudness();
    return 0;
}
