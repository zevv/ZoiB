/* make -C src native && cc -std=c11 -O2 -DZOIB_HOST -Isrc/shared \
 *   -Isrc/firmware/include -Isrc/firmware/native test/iq.c \
 *   src/.obj/host/native/libzhost.so -lm -o /tmp/iq-test && /tmp/iq-test
 */
#include "zhost.h"
#include <assert.h>
#include <complex.h>
#include <math.h>

enum { IQ = 15, N = 32768, START = ZOIA_BLOCK - 1 };
static int32_t i[N], q[N];

/* Start on the last sample of a block: Q must carry the impulse across it. */
static void impulse(int32_t level)
{
    zinst_t *s;
    int32_t input[ZOIA_BLOCK] = { [START] = level };
    assert(zhost_create(IQ, NULL, 0, &s) == ZOIB_OK);
    for (int n = 0; n < N; n += ZOIA_BLOCK) {
        assert(zhost_write_audio(s, 0, input, ZOIA_BLOCK) == ZOIB_OK);
        assert(zhost_process(s) == ZOIB_OK);
        assert(zhost_read_audio(s, 1, i + n, ZOIA_BLOCK) == ZOIB_OK);
        assert(zhost_read_audio(s, 2, q + n, ZOIA_BLOCK) == ZOIB_OK);
        input[START] = 0;
    }
    zhost_destroy(s);
    for (int n = 0; n < N; ++n) {
        if (n < START || n >= N - ZOIA_BLOCK) assert(!i[n] && !q[n]);
        assert((n & 1) ? !q[n] : !i[n]);
    }
}

static void check(double hz)
{
    double complex step = cexp(-I * (2 * acos(-1.) * hz / 48000));
    double complex a = 0, b = 0;
    for (int n = N - 1; n >= START; --n) {
        a = a * step + i[n];
        b = b * step + q[n];
    }
    assert(fabs(cabs(a) / 0x1p31 - 1) < 0.000003);
    assert(fabs(cabs(b) / 0x1p31 - 1) < 0.000003);
    /* The unwanted sideband must be at least 78 dB below the wanted one. */
    assert(cabs(a - I*b) < 0.0001259 * cabs(a + I*b));
}

int main(void)
{
    impulse(INT32_MIN);
    for (double hz = 20; hz < 20000; hz *= 1.02) check(hz);
    check(20000);

    /* Opposite polarity, 60 dB down: no gain normalization or gating. */
    int32_t ref_i = i[START], ref_q = q[START + 1];
    impulse(1 << 21);
    assert(fabs(i[START] + ref_i / 1024.) < 64);
    assert(fabs(q[START + 1] + ref_q / 1024.) < 64);
    return 0;
}
