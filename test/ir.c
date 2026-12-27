/* IR cooker: synthetic WAV images through ir_cook, results checked
 * with the same header and CRC code as the module.
 */
#include "ir.h"
#include "zir.h"
#include "test.h"
#include "noise.h"
#include <assert.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double pi = 3.14159265358979323846;
static uint8_t wav[24 * 1024 * 1024];
static int32_t file[(IR_FILE_LIMIT + 3) / 4];
static struct zir_file *const zir = (struct zir_file *)file;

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
static enum greatest_test_res cook(size_t size, struct ir_info *info, zoib_result want)
{
    struct zoib_blob blob = { wav, size };
    size_t out = 0;
    ASSERT_RC(want, ir_cook(&blob, file, sizeof file, &out, info));
    if (want != ZOIB_OK) PASS();
    ASSERT_RC(ZOIB_OK, zir_check(zir, (unsigned)out));
    ASSERT_EQ_FMT(sizeof *zir + 8u * info->length, out, "%zu");
    ASSERT_EQ_FMT((int32_t)info->length, zir->frames, "%" PRId32);
    PASS();
}

static double rt60, level, start;
static int bright;

static void setup(void *udata)
{
    (void)udata;
    noise_reset();
    rt60 = 1, level = 0, start = 0.5, bright = 0;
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
static const struct { unsigned tag, bits, rate; } rate_cases[] = {
    {1, 16, 8000}, {1, 24, 44100}, {1, 32, 48000}, {3, 32, 96000}, {0xfffe, 24, 192000}
};

static enum greatest_test_res cook_tone(unsigned i, struct ir_info *info)
{
    size_t size = build(rate_cases[i].tag, rate_cases[i].bits, 2, rate_cases[i].rate,
                        rate_cases[i].rate, tone);
    return cook(size, info, ZOIB_OK);
}

TEST rate_reports_source_and_full_length(unsigned i)
{
    struct ir_info info;
    CHECK_CALL(cook_tone(i, &info));
    ASSERT_EQ_FMT(rate_cases[i].rate, info.rate, "%" PRIu32);
    ASSERT_EQ_FMT((uint32_t)2, info.channels, "%" PRIu32);
    ASSERT_EQ_FMT(rate_cases[i].rate, info.frames, "%" PRIu32);
    ASSERT_EQ_FMT((uint32_t)ZIR_RATE, info.length, "%" PRIu32);
    ASSERT_EQ_FMT((uint32_t)0, info.knee, "%" PRIu32);
    ASSERT_EQ_FMT(0, info.cut, "%d");
    PASS();
}

TEST rate_keeps_level(unsigned i)
{
    struct ir_info info;
    CHECK_CALL(cook_tone(i, &info));
    double gain = rate_cases[i].rate / 48000.0 * pow(10, info.gain / 20), p0, p1;
    for (unsigned c = 0; c < 2; ++c) {
        double a = probe(12000, c, &p0), b = probe(36000, c, &p1);
        double want = (c ? 0.25 : 0.5) * gain;
        ASSERT_IN_RANGE(0, 20 * log10(a / want), 0.05);
        ASSERT_IN_RANGE(0, 20 * log10(b / want), 0.05);
    }
    if (GREATEST_IS_VERBOSE())
        printf("rate %6u: level %.4f dB, gain %.2f dB, shift %d\n", rate_cases[i].rate,
               20 * log10(probe(24000, 0, &p0) / (0.5 * gain)), info.gain, zir->shift);
    PASS();
}

TEST rate_keeps_frequency(unsigned i)
{
    struct ir_info info;
    CHECK_CALL(cook_tone(i, &info));
    for (unsigned c = 0; c < 2; ++c) {
        double p0, p1;
        probe(12000, c, &p0);
        probe(36000, c, &p1);
        /* 24000 frames are exactly 24000 cycles of 1 kHz at 48 kHz. */
        ASSERT_IN_RANGE(0, remainder(p1 - p0, 2 * pi), 1e-3);
    }
    PASS();
}

/* Noise from start decaying 60 dB in rt60 seconds over a flat floor at level dB. */
static double decay(double t, unsigned c)
{
    (void)c;
    double v = start * noise() * pow(10, -3 * t / rt60);
    return level ? v + start * noise() * pow(10, level / 20) : v;
}

static double silence(double t, unsigned c) { (void)t; (void)c; return 0; }

static double pulse(double t, unsigned c) { return t < 0.01 ? (c ? -0.3 : 0.6) * cos(2 * pi * 100 * t) : 0; }

static const struct { unsigned tag, bits; const char *name; } kinds[] = {
    {1, 16, "pcm16"}, {1, 24, "pcm24"}, {1, 32, "pcm32"}, {3, 32, "float32"}, {0xfffe, 24, "ext24"}
};

static enum greatest_test_res cook_pulse(unsigned kind, unsigned channels, struct ir_info *info)
{
    return cook(build(kinds[kind].tag, kinds[kind].bits, channels, 48000, 24000, pulse), info, ZOIB_OK);
}

TEST format_reports_channels_and_length(unsigned kind, unsigned channels)
{
    struct ir_info info;
    CHECK_CALL(cook_pulse(kind, channels, &info));
    ASSERT_EQ_FMT(channels, info.channels, "%" PRIu32);
    ASSERT_EQ_FMT((uint32_t)24000, info.length, "%" PRIu32);
    PASS();
}

TEST format_keeps_first_channel(unsigned kind, unsigned channels)
{
    struct ir_info info;
    CHECK_CALL(cook_pulse(kind, channels, &info));
    double gain = pow(10, info.gain / 20);
    for (unsigned n = 0; n < 480; ++n) {
        double want = 0.6 * cos(2 * pi * 100 * n / 48000.0) * gain;
        ASSERT_IN_RANGE(want, tap(n, 0), 1e-4 * gain);
    }
    PASS();
}

TEST format_maps_second_channel(unsigned kind, unsigned channels)
{
    struct ir_info info;
    CHECK_CALL(cook_pulse(kind, channels, &info));
    double gain = pow(10, info.gain / 20);
    for (unsigned n = 0; n < 480; ++n) {
        double want = 0.6 * cos(2 * pi * 100 * n / 48000.0) * gain;
        if (channels == 1)
            ASSERT_EQ_FMT(zir->taps[2*n], zir->taps[2*n+1], "%" PRId32);
        else
            ASSERT_IN_RANGE(-want / 2, tap(n, 1), 1e-4 * gain);
    }
    PASS();
}

TEST format_uses_full_range(unsigned kind, unsigned channels)
{
    struct ir_info info;
    CHECK_CALL(cook_pulse(kind, channels, &info));
    ASSERT_GTE(abs(zir->taps[0]), 1 << 30); /* range used */
    PASS();
}

/* Unsupported or malformed input. */
TEST silence_is_unsupported(void)
{
    struct ir_info info;
    CHECK_CALL(cook(build(1, 16, 2, 48000, 4800, silence), &info, ZOIB_ENOTSUP));
    PASS();
}

TEST truncated_data_is_malformed(void)
{
    struct ir_info info;
    size_t size = build(1, 16, 2, 48000, 4800, pulse);
    CHECK_CALL(cook(size - 1, &info, ZOIB_EBADMSG));
    PASS();
}

TEST eight_bit_pcm_is_unsupported(void)
{
    struct ir_info info;
    size_t size = build(1, 16, 2, 48000, 4800, pulse);
    wav[34] = 8;
    wav[32] = 2;
    CHECK_CALL(cook(size, &info, ZOIB_ENOTSUP)); /* 8 bit */
    PASS();
}

TEST rate_below_8000_is_unsupported(void)
{
    struct ir_info info;
    CHECK_CALL(cook(build(1, 16, 2, 7000, 4800, pulse), &info, ZOIB_ENOTSUP));
    PASS();
}

TEST non_wave_riff_is_malformed(void)
{
    struct ir_info info;
    size_t size = build(1, 16, 2, 48000, 4800, pulse);
    memcpy(wav + 8, "WAVX", 4);
    CHECK_CALL(cook(size, &info, ZOIB_EBADMSG));
    PASS();
}

TEST float_nan_is_malformed(void)
{
    struct ir_info info;
    size_t size = build(3, 32, 1, 48000, 4800, pulse);
    memset(wav + 44, 0xff, 4); /* NaN */
    CHECK_CALL(cook(size, &info, ZOIB_EBADMSG));
    PASS();
}

/* The module's check catches a damaged file. */
TEST module_check_catches_damaged_tap(void)
{
    struct ir_info info;
    CHECK_CALL(cook(build(1, 16, 2, 48000, 4800, pulse), &info, ZOIB_OK));
    unsigned bytes = sizeof *zir + 8u * info.length;
    zir->taps[100] ^= 1;
    ASSERT_RC(ZOIB_EINTEGRITY, zir_check(zir, bytes));
    PASS();
}

TEST module_check_rejects_shift_out_of_range(void)
{
    struct ir_info info;
    CHECK_CALL(cook(build(1, 16, 2, 48000, 4800, pulse), &info, ZOIB_OK));
    unsigned bytes = sizeof *zir + 8u * info.length;
    zir->shift = ZIR_SHIFT + 1;
    ASSERT_RC(ZOIB_EBADMSG, zir_check(zir, bytes));
    PASS();
}

/* Decay meets a -50 dB floor at 50/60 s. Cut there, with a fade. */
static enum greatest_test_res cook_floor(struct ir_info *info)
{
    rt60 = 1, level = -50;
    CHECK_CALL(cook(build(3, 32, 2, 48000, 3 * 48000, decay), info, ZOIB_OK));
    if (GREATEST_IS_VERBOSE())
        printf("floor: knee %.3f s, floor %.1f dB, cut %d\n", info->knee / 48000.0, info->floor, info->cut);
    PASS();
}

TEST floor_cuts_at_knee(void)
{
    struct ir_info info;
    CHECK_CALL(cook_floor(&info));
    ASSERT(info.cut);
    ASSERT_EQ_FMT(info.knee, info.length, "%" PRIu32);
    ASSERT_IN_RANGE(50 / 60.0, info.knee / 48000.0, 0.1);
    PASS();
}

TEST floor_reports_level(void)
{
    struct ir_info info;
    CHECK_CALL(cook_floor(&info));
    ASSERT_IN_RANGE(-50, info.floor, 3);
    PASS();
}

TEST floor_cut_fades_to_zero(void)
{
    struct ir_info info;
    CHECK_CALL(cook_floor(&info));
    ASSERT_EQ_FMT(0, zir->taps[2*info.length-2], "%" PRId32);
    ASSERT_EQ_FMT(0, zir->taps[2*info.length-1], "%" PRId32);
    PASS();
}

/* The same at 44.1 kHz, 24 bit. */
TEST floor_cuts_at_knee_from_44100_pcm24(void)
{
    struct ir_info info;
    rt60 = 1, level = -50;
    CHECK_CALL(cook(build(1, 24, 2, 44100, 3 * 44100, decay), &info, ZOIB_OK));
    ASSERT(info.cut);
    ASSERT_IN_RANGE(50 / 60.0, info.knee / 48000.0, 0.1);
    PASS();
}

/* Clean decays to -90 and -180 dB: no floor. */
TEST clean_decay_has_no_floor(double seconds)
{
    struct ir_info info;
    rt60 = seconds;
    CHECK_CALL(cook(build(3, 32, 2, 48000, 3 * 48000, decay), &info, ZOIB_OK));
    ASSERT_EQ_FMT((uint32_t)0, info.knee, "%" PRIu32);
    ASSERT_EQ_FMT(0, info.cut, "%d");
    ASSERT_EQ_FMT((uint32_t)3 * 48000, info.length, "%" PRIu32);
    PASS();
}

/* 6 s decay: limited to 4 s with a fade, no floor. */
static enum greatest_test_res cook_long(struct ir_info *info)
{
    rt60 = 6;
    return cook(build(3, 32, 2, 48000, 6 * 48000, decay), info, ZOIB_OK);
}

TEST long_decay_is_limited_without_floor(void)
{
    struct ir_info info;
    CHECK_CALL(cook_long(&info));
    ASSERT_EQ_FMT((uint32_t)0, info.knee, "%" PRIu32);
    ASSERT_EQ_FMT(0, info.cut, "%d");
    ASSERT_EQ_FMT((uint32_t)ZIR_FRAMES, info.length, "%" PRIu32);
    ASSERT_EQ_FMT((uint32_t)6 * 48000, info.frames, "%" PRIu32);
    PASS();
}

TEST long_decay_fades_to_zero(void)
{
    struct ir_info info;
    CHECK_CALL(cook_long(&info));
    ASSERT_EQ_FMT(0, zir->taps[2*ZIR_FRAMES-2], "%" PRId32);
    ASSERT_EQ_FMT(0, zir->taps[2*ZIR_FRAMES-1], "%" PRId32);
    PASS();
}

/* Ends in digital silence: no floor. */
TEST digital_silence_end_has_no_floor(void)
{
    struct ir_info info;
    rt60 = 0.5;
    CHECK_CALL(cook(build(1, 16, 1, 48000, 4 * 48000, decay), &info, ZOIB_OK));
    ASSERT_EQ_FMT((uint32_t)0, info.knee, "%" PRIu32);
    ASSERT_EQ_FMT((uint32_t)ZIR_FRAMES, info.length, "%" PRIu32);
    PASS();
}

/* Same shape 40 dB apart at the source: same result, gains 40 dB apart. */
TEST source_level_changes_only_gain(void)
{
    struct ir_info loud, quiet;
    rt60 = 1, level = 0, start = 0.5, noise_seed = 7;
    CHECK_CALL(cook(build(3, 32, 2, 48000, 48000, decay), &loud, ZOIB_OK));
    double e = energy(loud.length);
    start = 0.005, noise_seed = 7;
    CHECK_CALL(cook(build(3, 32, 2, 48000, 48000, decay), &quiet, ZOIB_OK));
    ASSERT_IN_RANGE(e, energy(quiet.length), 0.01);
    ASSERT_IN_RANGE(40, quiet.gain - loud.gain, 0.01);
    PASS();
}

/* A unit impulse has unity loudness gain: nothing applied. */
static double impulse(double t, unsigned c) { (void)c; return t == 0 ? 1 : 0; }

/* One-pole low-pass at about 300 Hz against high-pass at about 3 kHz. The
 * source level drops out with the scaling, so compare the plain energy of
 * the results. The pink reference weighs the bass more than K-weighting
 * cuts it, so the dark IR is louder per plain energy and ends with less. */
static double tilt(double t, unsigned c)
{
    static double state[2];
    double k = bright ? 0.675 : 0.0385, v = noise();
    if (t == 0) state[c & 1] = 0;
    state[c & 1] += k * (v - state[c & 1]);
    v = bright ? v - state[c & 1] : state[c & 1];
    return 0.5 * v * pow(10, -3 * t);
}

TEST unit_impulse_has_unity_gain(void)
{
    struct ir_info info;
    CHECK_CALL(cook(build(3, 32, 1, 48000, 4800, impulse), &info, ZOIB_OK));
    ASSERT_IN_RANGE(0, info.gain, 0.01);
    ASSERT_EQ_FMT(1.0, tap(0, 0), "%g");
    ASSERT_EQ_FMT(1.0, tap(0, 1), "%g");
    PASS();
}

TEST dark_ir_ends_with_less_plain_energy(void)
{
    struct ir_info info;
    double e[2];
    for (bright = 0; bright < 2; ++bright) {
        CHECK_CALL(cook(build(3, 32, 2, 48000, 48000, tilt), &info, ZOIB_OK));
        e[bright] = energy(info.length);
    }
    if (GREATEST_IS_VERBOSE())
        printf("loudness: dark %.2f dB, bright %.2f dB plain energy\n", e[0], e[1]);
    ASSERT_LT(e[0], e[1] - 3);
    PASS();
}

SUITE(rates)
{
    SET_SETUP(setup, NULL);
    for (unsigned i = 0; i < sizeof rate_cases / sizeof *rate_cases; ++i) {
        char name[16];
        snprintf(name, sizeof name, "%u", rate_cases[i].rate);
        greatest_set_test_suffix(name);
        RUN_TESTp(rate_reports_source_and_full_length, i);
        greatest_set_test_suffix(name);
        RUN_TESTp(rate_keeps_level, i);
        greatest_set_test_suffix(name);
        RUN_TESTp(rate_keeps_frequency, i);
    }
}

SUITE(formats)
{
    SET_SETUP(setup, NULL);
    for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; ++i)
        for (unsigned channels = 1; channels <= 4; ++channels) {
            char name[16];
            snprintf(name, sizeof name, "%s_%u", kinds[i].name, channels);
            greatest_set_test_suffix(name);
            RUN_TESTp(format_reports_channels_and_length, i, channels);
            greatest_set_test_suffix(name);
            RUN_TESTp(format_keeps_first_channel, i, channels);
            greatest_set_test_suffix(name);
            RUN_TESTp(format_maps_second_channel, i, channels);
            greatest_set_test_suffix(name);
            RUN_TESTp(format_uses_full_range, i, channels);
        }
    RUN_TEST(silence_is_unsupported);
    RUN_TEST(truncated_data_is_malformed);
    RUN_TEST(eight_bit_pcm_is_unsupported);
    RUN_TEST(rate_below_8000_is_unsupported);
    RUN_TEST(non_wave_riff_is_malformed);
    RUN_TEST(float_nan_is_malformed);
    RUN_TEST(module_check_catches_damaged_tap);
    RUN_TEST(module_check_rejects_shift_out_of_range);
}

SUITE(floors)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(floor_cuts_at_knee);
    RUN_TEST(floor_reports_level);
    RUN_TEST(floor_cut_fades_to_zero);
    RUN_TEST(floor_cuts_at_knee_from_44100_pcm24);
    greatest_set_test_suffix("rt60_1");
    RUN_TESTp(clean_decay_has_no_floor, 1.0);
    greatest_set_test_suffix("rt60_2");
    RUN_TESTp(clean_decay_has_no_floor, 2.0);
    RUN_TEST(long_decay_is_limited_without_floor);
    RUN_TEST(long_decay_fades_to_zero);
    RUN_TEST(digital_silence_end_has_no_floor);
}

SUITE(levels)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(source_level_changes_only_gain);
}

SUITE(loudness)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(unit_impulse_has_unity_gain);
    RUN_TEST(dark_ir_ends_with_less_plain_energy);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(rates);
    RUN_SUITE(formats);
    RUN_SUITE(floors);
    RUN_SUITE(levels);
    RUN_SUITE(loudness);
    GREATEST_MAIN_END();
}
