/* Module tests on the native host (libzhost): one instance per test,
 * audio in whole blocks at 48 kHz. Include once, after test.h. */
#ifndef TEST_MODULE_H
#define TEST_MODULE_H
#include <initializer_list>
#include <math.h>
#include "zhost.h"

constexpr int RATE = 48000, BLOCKS_PER_SECOND = RATE / ZOIA_BLOCK, SECOND = RATE;

/* One audio jack and the samples that process() writes to it or reads
 * from it. */
struct jack_audio {
    int jack;
    int32_t *samples;
};
using audio_jacks = std::initializer_list<jack_audio>;

/* Run count samples through m, one block at a time: write each input
 * block, process, read each output block. */
static enum greatest_test_res process(zinst_t *m, size_t count, audio_jacks in, audio_jacks out)
{
    ASSERT_EQ(0u, count % ZOIA_BLOCK);
    for (size_t n = 0; n < count; n += ZOIA_BLOCK) {
        for (const auto &a : in)
            ASSERT_RC(ZOIB_OK, zhost_write_audio(m, a.jack, a.samples + n, ZOIA_BLOCK));
        ASSERT_RC(ZOIB_OK, zhost_process(m));
        for (const auto &a : out)
            ASSERT_RC(ZOIB_OK, zhost_read_audio(m, a.jack, a.samples + n, ZOIA_BLOCK));
    }
    PASS();
}

/* count samples of a sine at hz with the given peak. */
static void sine(int32_t *x, size_t count, double hz, double peak)
{
    for (size_t n = 0; n < count; ++n) x[n] = (int32_t)lrint(peak * sin(2 * acos(-1.) * hz * n / (double)RATE));
}

#endif
