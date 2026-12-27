#include "zhost.h"
#include "test.h"
#include <inttypes.h>
#include <complex.h>
#include <math.h>

enum { IQ = 15, N = 32768, START = ZOIA_BLOCK - 1, FREQS = 400 };
static const int32_t levels[2] = { INT32_MIN, 1 << 21 };
static const char *const level_names[2] = { "full", "minus60db" };

/* Impulse responses and spectra are computed once per runner and only
 * read by the tests. */
static int32_t i[2][N], q[2][N];
static enum greatest_test_res responses[2];
static int computed[2];
static double complex a[FREQS], b[FREQS];
static unsigned freqs;

/* Start on the last sample of a block: Q must carry the impulse across it. */
static enum greatest_test_res impulse(unsigned k)
{
    zinst_t *s;
    int32_t input[ZOIA_BLOCK] = { [START] = levels[k] };
    ASSERT_RC(ZOIB_OK, zhost_create(IQ, NULL, 0, &s));
    for (int n = 0; n < N; n += ZOIA_BLOCK) {
        ASSERT_RC(ZOIB_OK, zhost_write_audio(s, 0, input, ZOIA_BLOCK));
        ASSERT_RC(ZOIB_OK, zhost_process(s));
        ASSERT_RC(ZOIB_OK, zhost_read_audio(s, 1, i[k] + n, ZOIA_BLOCK));
        ASSERT_RC(ZOIB_OK, zhost_read_audio(s, 2, q[k] + n, ZOIA_BLOCK));
        input[START] = 0;
    }
    zhost_destroy(s);
    PASS();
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
    double complex step = cexp(-I * (2 * acos(-1.) * hz / 48000));
    double complex x = 0, y = 0;
    for (int n = N - 1; n >= START; --n) {
        x = x * step + i[0][n];
        y = y * step + q[0][n];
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

TEST impulse_runs(unsigned k)
{
    CHECK_CALL(response(k));
    PASS();
}

TEST iq_silent_outside_impulse(unsigned k)
{
    CHECK_CALL(response(k));
    for (int n = 0; n < N; ++n)
        if (n < START || n >= N - ZOIA_BLOCK) {
            ASSERT_EQ_FMT(0, i[k][n], "%" PRId32);
            ASSERT_EQ_FMT(0, q[k][n], "%" PRId32);
        }
    PASS();
}

TEST iq_alternate_samples_are_zero(unsigned k)
{
    CHECK_CALL(response(k));
    for (int n = 0; n < N; ++n)
        ASSERT_EQ_FMT(0, (n & 1) ? q[k][n] : i[k][n], "%" PRId32);
    PASS();
}

TEST i_has_unity_gain(void)
{
    CHECK_CALL(spectrum());
    for (unsigned f = 0; f < freqs; ++f) ASSERT_IN_RANGE(1, cabs(a[f]) / 0x1p31, 0.000003);
    PASS();
}

TEST q_has_unity_gain(void)
{
    CHECK_CALL(spectrum());
    for (unsigned f = 0; f < freqs; ++f) ASSERT_IN_RANGE(1, cabs(b[f]) / 0x1p31, 0.000003);
    PASS();
}

/* The unwanted sideband must be at least 78 dB below the wanted one. */
TEST unwanted_sideband_is_78db_down(void)
{
    CHECK_CALL(spectrum());
    for (unsigned f = 0; f < freqs; ++f)
        ASSERT_LT(cabs(a[f] - I*b[f]), 0.0001259 * cabs(a[f] + I*b[f]));
    PASS();
}

/* Opposite polarity, 60 dB down: no gain normalization or gating. */
TEST quiet_opposite_impulse_scales_linearly(void)
{
    CHECK_CALL(response(0));
    CHECK_CALL(response(1));
    ASSERT_IN_RANGE(-i[0][START] / 1024., i[1][START], 64);
    ASSERT_IN_RANGE(-q[0][START + 1] / 1024., q[1][START + 1], 64);
    PASS();
}

SUITE(impulse_response)
{
    for (unsigned k = 0; k < 2; ++k) {
        greatest_set_test_suffix(level_names[k]);
        RUN_TESTp(impulse_runs, k);
        greatest_set_test_suffix(level_names[k]);
        RUN_TESTp(iq_silent_outside_impulse, k);
        greatest_set_test_suffix(level_names[k]);
        RUN_TESTp(iq_alternate_samples_are_zero, k);
    }
    RUN_TEST(quiet_opposite_impulse_scales_linearly);
}

SUITE(frequency_response)
{
    RUN_TEST(i_has_unity_gain);
    RUN_TEST(q_has_unity_gain);
    RUN_TEST(unwanted_sideband_is_78db_down);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(impulse_response);
    RUN_SUITE(frequency_response);
    GREATEST_MAIN_END();
}
