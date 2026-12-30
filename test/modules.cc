/* Shipped modules on the native host (libzhost), one suite per module,
 * each with at least one stated property. Add a suite here for a new
 * module; module.h has the block loop. Conv and NAM are pedal-only:
 * conv.cc tests the Conv engine, NAM has no host build. */
#include <inttypes.h>
#include <string.h>
#include "test.h"
#include "module.h"

/* FIDs and jacks, as in the module sources. */
enum { REPITCH = 2, TRANSPORT = 3, SYNC_LFO = 4, IQ = 15 };
enum { REPITCH_IN, REPITCH_SHIFT, REPITCH_OUT };
enum { TRANSPORT_TEMPO, TRANSPORT_RUN, TRANSPORT_RESET };
enum { SYNC_LFO_OUT };
enum { IQ_IN, IQ_I, IQ_Q };

static zinst_t *pitch, *transport, *lfo;

static void setup(void *udata)
{
    (void)udata;
    pitch = transport = lfo = nullptr;
}

static void teardown(void *udata)
{
    (void)udata;
    zhost_destroy(pitch);
    zhost_destroy(transport);
    zhost_destroy(lfo);
}

/* Repitch: one second of input, measured over its last half. */

enum { AMPLITUDE = 1 << 30 };
static int32_t in[SECOND], out[SECOND];

static enum greatest_test_res shift(int32_t cv)
{
    ASSERT_RC(ZOIB_OK, zhost_create(REPITCH, nullptr, 0, &pitch));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(pitch, REPITCH_SHIFT, cv));
    CHECK_CALL(process(pitch, SECOND, {{ REPITCH_IN, in }}, {{ REPITCH_OUT, out }}));
    PASS();
}

/* Rising zero crossings in the last half second. */
static unsigned crossings(const int32_t *x)
{
    unsigned k = 0;
    for (int n = SECOND / 2; n < SECOND; ++n) k += x[n - 1] < 0 && x[n] >= 0;
    return k;
}

/* Within the input level, plus the overshoot of the interpolation filter. */
static enum greatest_test_res bounded(void)
{
    for (int n = 0; n < SECOND; ++n) ASSERT_IN_RANGE(0, out[n], AMPLITUDE + AMPLITUDE / 64);
    PASS();
}

TEST repitch_keeps_silence(void)
{
    memset(in, 0, sizeof in);
    CHECK_CALL(shift(0));
    for (int n = 0; n < SECOND; ++n) ASSERT_EQ_FMT(0, out[n], "%" PRId32);
    PASS();
}

/* The center of the shift control is unity. */
TEST repitch_at_center_keeps_the_pitch(void)
{
    sine(in, SECOND, 441, AMPLITUDE);
    CHECK_CALL(shift(0));
    CHECK_CALL(bounded());
    ASSERT_IN_RANGE(crossings(in), crossings(out), 1);
    PASS();
}

/* 0.1 above the center is one octave up. */
TEST repitch_octave_up_doubles_the_frequency(void)
{
    sine(in, SECOND, 441, AMPLITUDE);
    CHECK_CALL(shift(0x0ccccccd));
    CHECK_CALL(bounded());
    ASSERT_IN_RANGE(2 * crossings(in), crossings(out), 4);
    PASS();
}

/* Transport and Sync LFO: blocks run in the order of the pedal, the
 * shared time first. Sync LFO reads the position that Transport publishes. */

static enum greatest_test_res run(unsigned blocks, int32_t *cv)
{
    for (unsigned b = 0; b < blocks; ++b) {
        ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
        if (transport) ASSERT_RC(ZOIB_OK, zhost_process(transport));
        ASSERT_RC(ZOIB_OK, zhost_process(lfo));
        ASSERT_RC(ZOIB_OK, zhost_read_cv(lfo, SYNC_LFO_OUT, &cv[b]));
        ASSERT(cv[b] >= 0);
    }
    PASS();
}

static enum greatest_test_res create_timeline(void)
{
    ASSERT_RC(ZOIB_OK, zhost_create(TRANSPORT, nullptr, 0, &transport));
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_LFO, nullptr, 0, &lfo));
    PASS();
}

TEST sync_lfo_without_transport_is_zero(void)
{
    int32_t cv[100];
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_LFO, nullptr, 0, &lfo));
    CHECK_CALL(run(100, cv));
    for (unsigned b = 0; b < 100; ++b) ASSERT_EQ_FMT(0, cv[b], "%" PRId32);
    PASS();
}

/* Default 66 BPM: a quarter note lasts 750 * 60 / 66 = 681.8 blocks. The
 * default saw rises through each quarter and falls once at its end. */
TEST saw_wraps_once_per_quarter_at_the_tempo(void)
{
    static int32_t cv[3 * BLOCKS_PER_SECOND];
    unsigned wraps[4], nwrap = 0;
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(3 * BLOCKS_PER_SECOND, cv));
    for (unsigned b = 1; b < 3 * BLOCKS_PER_SECOND; ++b) {
        if (cv[b] >= cv[b - 1]) continue;
        ASSERT(nwrap < 4);
        wraps[nwrap++] = b;
    }
    ASSERT_EQ(3u, nwrap);
    ASSERT_IN_RANGE(682, wraps[1] - wraps[0], 1);
    ASSERT_IN_RANGE(682, wraps[2] - wraps[1], 1);
    PASS();
}

TEST stopped_transport_holds_the_wave(void)
{
    int32_t cv[100];
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(100, cv));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 0));
    CHECK_CALL(run(100, cv));
    for (unsigned b = 2; b < 100; ++b) ASSERT_EQ_FMT(cv[1], cv[b], "%" PRId32);
    ASSERT(cv[1] > 0);
    PASS();
}

TEST reset_returns_the_wave_to_zero(void)
{
    int32_t cv[300];
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(300, cv));
    ASSERT(cv[299] > 0x10000000);
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, 0x7fffffff));
    CHECK_CALL(run(3, cv));
    ASSERT_LT(cv[2], cv[0]);
    ASSERT_LT(cv[2], 0x01000000);
    PASS();
}

/* IQ: impulse responses at full scale and 60 dB down, and the spectra of
 * the full-scale one. The impulse sits on the last sample of a block: Q
 * must carry it across. Each is computed once and only read by the tests. */

enum { IMPULSE = 32768, START = ZOIA_BLOCK - 1, FREQS = 400 };
static const int32_t levels[2] = { INT32_MIN, 1 << 21 };
static const char *const level_names[2] = { "full", "minus60db" };
static int32_t i[2][IMPULSE], q[2][IMPULSE];
static enum greatest_test_res responses[2];
static int computed[2];
struct phasor {
    double re, im;
};
static phasor a[FREQS], b[FREQS];
static unsigned freqs;

static enum greatest_test_res impulse(unsigned k)
{
    static int32_t x[IMPULSE];
    zinst_t *iq;
    memset(x, 0, sizeof x);
    x[START] = levels[k];
    ASSERT_RC(ZOIB_OK, zhost_create(IQ, nullptr, 0, &iq));
    enum greatest_test_res res = process(iq, IMPULSE, {{ IQ_IN, x }},
                                         {{ IQ_I, i[k] }, { IQ_Q, q[k] }});
    zhost_destroy(iq);
    return res;
}

static enum greatest_test_res response(unsigned k)
{
    if (!computed[k]) {
        computed[k] = 1;
        responses[k] = impulse(k);
    }
    return responses[k];
}

static void transform(double hz)
{
    double w = 2 * acos(-1.) * hz / (double)RATE;
    double sr = cos(w), si = -sin(w);
    phasor x = {0, 0}, y = {0, 0};
    for (int n = IMPULSE - 1; n >= START; --n) {
        x = {x.re * sr - x.im * si + (double)i[0][n], x.re * si + x.im * sr};
        y = {y.re * sr - y.im * si + (double)q[0][n], y.re * si + y.im * sr};
    }
    a[freqs] = x;
    b[freqs++] = y;
}

static enum greatest_test_res spectrum(void)
{
    CHECK_CALL(response(0));
    if (!freqs) {
        for (double hz = 20; hz < 20000; hz *= 1.02) transform(hz);
        transform(20000);
    }
    PASS();
}

TEST iq_is_silent_outside_the_impulse(unsigned k)
{
    CHECK_CALL(response(k));
    for (int n = 0; n < IMPULSE; ++n)
        if (n < START || n >= IMPULSE - ZOIA_BLOCK) {
            ASSERT_EQ_FMT(0, i[k][n], "%" PRId32);
            ASSERT_EQ_FMT(0, q[k][n], "%" PRId32);
        }
    PASS();
}

TEST iq_alternate_samples_are_zero(unsigned k)
{
    CHECK_CALL(response(k));
    for (int n = 0; n < IMPULSE; ++n)
        ASSERT_EQ_FMT(0, (n & 1) ? q[k][n] : i[k][n], "%" PRId32);
    PASS();
}

/* Opposite polarity, 60 dB down: no gain normalization or gating. */
TEST iq_quiet_opposite_impulse_scales_linearly(void)
{
    CHECK_CALL(response(0));
    CHECK_CALL(response(1));
    ASSERT_IN_RANGE(-i[0][START] / 1024., i[1][START], 64);
    ASSERT_IN_RANGE(-q[0][START + 1] / 1024., q[1][START + 1], 64);
    PASS();
}

TEST iq_i_and_q_have_unity_gain(void)
{
    CHECK_CALL(spectrum());
    for (unsigned f = 0; f < freqs; ++f) {
        ASSERT_IN_RANGE(1, hypot(a[f].re, a[f].im) / 0x1p31, 0.000003);
        ASSERT_IN_RANGE(1, hypot(b[f].re, b[f].im) / 0x1p31, 0.000003);
    }
    PASS();
}

/* The unwanted sideband must be at least 78 dB below the wanted one. */
TEST iq_unwanted_sideband_is_78db_down(void)
{
    CHECK_CALL(spectrum());
    // a - jb and a + jb.
    for (unsigned f = 0; f < freqs; ++f)
        ASSERT_LT(hypot(a[f].re + b[f].im, a[f].im - b[f].re),
                  0.0001259 * hypot(a[f].re - b[f].im, a[f].im + b[f].re));
    PASS();
}

SUITE(repitch)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(repitch_keeps_silence);
    RUN_TEST(repitch_at_center_keeps_the_pitch);
    RUN_TEST(repitch_octave_up_doubles_the_frequency);
}

SUITE(sync_lfo)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(sync_lfo_without_transport_is_zero);
    RUN_TEST(saw_wraps_once_per_quarter_at_the_tempo);
    RUN_TEST(stopped_transport_holds_the_wave);
    RUN_TEST(reset_returns_the_wave_to_zero);
}

SUITE(iq)
{
    for (unsigned k = 0; k < 2; ++k) {
        greatest_set_test_suffix(level_names[k]);
        RUN_TESTp(iq_is_silent_outside_the_impulse, k);
        greatest_set_test_suffix(level_names[k]);
        RUN_TESTp(iq_alternate_samples_are_zero, k);
    }
    RUN_TEST(iq_quiet_opposite_impulse_scales_linearly);
    RUN_TEST(iq_i_and_q_have_unity_gain);
    RUN_TEST(iq_unwanted_sideband_is_78db_down);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(repitch);
    RUN_SUITE(sync_lfo);
    RUN_SUITE(iq);
    GREATEST_MAIN_END();
}
