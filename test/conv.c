/* IR Room engine, both tiers: a 4 s stereo IR against a float reference,
 * and SDRAM line fills per callback from the cache model in conv-cache.c.
 * cc -std=c11 -O2 -c test/conv-cache.c -o /tmp/conv-cache.o && \
 * cc -std=c11 -O2 -DZOIB_HOST -fsanitize=thread -Isrc/shared \
 *   -Isrc/firmware/include -Isrc/firmware/lib -Isrc/firmware/native \
 *   -Isrc/firmware/packages/module/conv -c test/conv.c -o /tmp/conv.o && \
 * cc /tmp/conv.o /tmp/conv-cache.o -lm -o /tmp/conv-test && /tmp/conv-test
 */
#include "engine.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

extern int cache_on;
void cache_watch(const void *p, size_t size);
unsigned long cache_fills(void);

/* Compare whole windows after the IR covers the input. Count the fills
 * over the last 256 callbacks, two full tail hops. */
enum { LENGTH = 5 * ROOM_RATE, WINDOW = 512, WINDOWS = 8, SETTLED = 256 };
static int32_t ir[2 * ROOM_FRAMES], in[LENGTH], out[2][LENGTH];

/* Native counterpart of the firmware sine table, as in the native host. */
int32_t zhost_sine_sample(uint16_t index)
{
    double s = sin(index * (0x1.921fb54442d18p2 / 65536.0)) * 0x1p31;
    return s >= INT32_MAX ? INT32_MAX : s <= INT32_MIN ? INT32_MIN : (int32_t)s;
}

/* Uniform in [-1, 1), fixed seed. */
static double noise(void)
{
    static uint64_t x = 1;
    x = x * 6364136223846793005u + 1442695040888963407u;
    return (int64_t)x / 0x1p63;
}

/* Independent noise per channel, 60 dB decay over 4 s, peak channel L2
 * norm 0.25. Input is noise with RMS 0.1. */
static void signals(void)
{
    static double d[2 * ROOM_FRAMES];
    double norm[2] = {0, 0};
    for (int k = 0; k < 2 * ROOM_FRAMES; ++k) {
        d[k] = noise() * exp(-6.9 * (k / 2) / ROOM_FRAMES);
        norm[k & 1] += d[k] * d[k];
    }
    double g = 0.25 / sqrt(fmax(norm[0], norm[1])) * 0x1p31;
    for (int k = 0; k < 2 * ROOM_FRAMES; ++k)
        ir[k] = (int32_t)lround(d[k] * g);
    for (int n = 0; n < LENGTH; ++n)
        in[n] = (int32_t)lround(noise() * 0.1 * sqrt(3) * 0x1p31);
}

int main(void)
{
    signals();
    struct engine *e = calloc(1, sizeof *e);
    assert(e && (e->fast = calloc(1, sizeof *e->fast)));
    struct room_ir room = { ir, ROOM_FRAMES, 0 };
    while (!prepare(e, &room));
    assert(e->head.count == EARLY && e->tail.count == LATE);

    cache_watch(e, sizeof *e);
    unsigned long sum = 0, peak = 0;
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

    double signal = 0, error = 0;
    for (int w = 0; w < WINDOWS; ++w) {
        int start = DELAY + ROOM_FRAMES + w * 5000;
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
    printf("conv: SNR %.1f dB, line fills per callback %.0f average, %lu peak\n",
           snr, (double)sum / SETTLED, peak);
    assert(snr >= 75);
    return 0;
}
