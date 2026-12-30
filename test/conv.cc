/* IR Room engine, both tiers: a 4 s stereo IR against a float reference,
 * and SDRAM line fills per callback from the cache model in conv-cache.cc. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "engine.h"
#include "test.h"
#include "noise.h"

extern int cache_on;
void cache_watch(const void *p, size_t size);
unsigned long cache_fills(void);

/* Compare whole windows after the IR covers the input. Count the fills
 * over the last 256 callbacks, two full tail hops. */
constexpr int LENGTH = 5 * ROOM_RATE, WINDOW = 512, WINDOWS = 8, SETTLED = 256;
static int32_t ir[2 * ROOM_FRAMES], in[LENGTH], out[2][LENGTH];

/* Native counterpart of the firmware sine table, as in the native host. */
int32_t zhost_sine_sample(uint16_t index)
{
    double s = sin(index * (0x1.921fb54442d18p2 / 65536.0)) * 0x1p31;
    return s >= INT32_MAX ? INT32_MAX : s <= INT32_MIN ? INT32_MIN : (int32_t)s;
}

/* Independent noise per channel, 60 dB decay over 4 s, peak channel L2
 * norm 0.25. Input is noise with RMS 0.1. */
static void signals(void)
{
    static double d[2 * ROOM_FRAMES];
    double norm[2] = {0, 0};
    for (int k = 0; k < 2 * ROOM_FRAMES; ++k) {
        d[k] = noise() * exp(-6.9 * (k / 2) / (double)ROOM_FRAMES);
        norm[k & 1] += d[k] * d[k];
    }
    double g = 0.25 / sqrt(fmax(norm[0], norm[1])) * 0x1p31;
    for (int k = 0; k < 2 * ROOM_FRAMES; ++k)
        ir[k] = (int32_t)lround(d[k] * g);
    for (int n = 0; n < LENGTH; ++n)
        in[n] = (int32_t)lround(noise() * 0.1 * sqrt(3) * 0x1p31);
}

/* The engine runs once per runner; the tests only read its results. */
static struct engine *e;
static int head_count, tail_count, rendered;
static unsigned long sum, peak;
static enum greatest_test_res run;

static enum greatest_test_res render_all(void)
{
    noise_reset();
    signals();
    e = (engine *)calloc(1, sizeof *e);
    ASSERT(e);
    e->fast = (scratch *)calloc(1, sizeof *e->fast);
    ASSERT(e->fast);
    struct room_ir room = { ir, ROOM_FRAMES, 0 };
    while (!prepare(e, &room));
    head_count = e->head.count;
    tail_count = e->tail.count;

    cache_watch(e, sizeof *e);
    for (int n = 0; n < LENGTH; n += ZOIA_BLOCK) {
        cache_on = 1;
        render(e, in + n, out[0] + n, out[1] + n);
        cache_on = 0;
        unsigned long f = cache_fills();
        if (n >= LENGTH - SETTLED * ZOIA_BLOCK) {
            sum += f;
            peak = f > peak ? f : peak;
        }
    }
    PASS();
}

static enum greatest_test_res engine(void)
{
    if (!rendered) {
        rendered = 1;
        run = render_all();
    }
    return run;
}

TEST prepare_splits_head_and_tail(void)
{
    CHECK_CALL(engine());
    ASSERT_EQ_FMT((int)EARLY, head_count, "%d");
    ASSERT_EQ_FMT((int)LATE, tail_count, "%d");
    PASS();
}

TEST output_matches_float_reference(void)
{
    CHECK_CALL(engine());
    double signal = 0, error = 0;
    for (int w = 0; w < WINDOWS; ++w) {
        int start = (int)DELAY + ROOM_FRAMES + w * 5000;
        for (int n = start; n < start + WINDOW; ++n)
            for (int c = 0; c < 2; ++c) {
                double y = 0;
                for (int k = 0; k < ROOM_FRAMES; ++k)
                    y += (double)ir[2 * k + c] * in[n - DELAY - k];
                y /= 0x1p31;
                signal += y * y;
                error += (out[c][n] - y) * (out[c][n] - y);
            }
    }
    double snr = 10 * log10(signal / error);
    if (GREATEST_IS_VERBOSE())
        printf("conv: SNR %.1f dB, line fills per callback %.0f average, %lu peak\n",
               snr, (double)sum / (double)SETTLED, peak);
    ASSERT_GTE(snr, 75);
    PASS();
}

SUITE(room)
{
    RUN_TEST(prepare_splits_head_and_tail);
    RUN_TEST(output_matches_float_reference);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(room);
    GREATEST_MAIN_END();
}
