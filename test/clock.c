/* cc -std=c11 -Iout/sdk/include test/clock.c -Lout/sdk/lib -lzoib \
 *    -Wl,-rpath,"$PWD/out/sdk/lib" -o /tmp/clock-test && /tmp/clock-test
 */
#include "zoib.h"
#include <assert.h>

struct fake {
    uint64_t now;
    unsigned sends, reads;
    zoib_result clock_error, delay_error;
};

static zoib_result monotonic_ms(void *ctx, uint64_t *out)
{
    struct fake *f = ctx;
    if (f->clock_error) return f->clock_error;
    *out = f->now;
    return ZOIB_OK;
}

static zoib_result delay_ms(void *ctx, unsigned ms)
{
    struct fake *f = ctx;
    if (f->delay_error) return f->delay_error;
    f->now += ms;
    return ZOIB_OK;
}

static zoib_result transmit(void *ctx, const uint8_t *bytes, size_t size)
{
    struct fake *f = ctx;
    assert(bytes && size);
    ++f->sends;
    return ZOIB_OK;
}

static zoib_result receive(void *ctx, uint8_t *bytes, size_t capacity, unsigned timeout,
                           size_t *received)
{
    struct fake *f = ctx;
    assert(capacity && f->reads < 4);
    assert(timeout == (f->reads % 2 ? 3u : 7u));
    ++f->reads;
    f->now += timeout < 4 ? timeout : 4;
    bytes[0] = 0xfe; /* unrelated MIDI must not restart the deadline */
    *received = 1;
    return ZOIB_OK;
}

int main(void)
{
    assert(zoib_abi_version() == ZOIB_ABI_VERSION);
    struct fake f = {0};
    struct zoib_io io = { &f, transmit, receive, monotonic_ms, NULL };
    zoib_session *s = NULL;
    assert(zoib_create(&io, 7, 2, &s) == ZOIB_EINVAL);
    io.delay_ms = delay_ms;
    io.monotonic_ms = NULL;
    assert(zoib_create(&io, 7, 2, &s) == ZOIB_EINVAL);
    io.monotonic_ms = monotonic_ms;
    f.clock_error = ZOIB_EIO;
    assert(zoib_create(&io, 7, 2, &s) == ZOIB_EIO);
    f.clock_error = ZOIB_OK;
    assert(zoib_create(&io, 7, 2, &s) == ZOIB_OK);
    assert(zoib_ping(s) == ZOIB_ETIMEDOUT);
    assert(f.sends == 2 && f.reads == 4 && f.now == 14);
    f.clock_error = ZOIB_ETIMEDOUT;
    assert(zoib_ping(s) == ZOIB_ETIMEDOUT);
    assert(f.sends == 3 && f.reads == 4); /* not a receive timeout */
    f.clock_error = ZOIB_OK;

    const uint8_t keys[] = { 1, 2 };
    assert(zoib_panel_press(s, 1, keys, 2) == ZOIB_OK);
    assert(f.now == 14 + 20 + 110 && f.sends == 7);
    f.delay_error = ZOIB_EIO;
    assert(zoib_panel_press(s, 1, keys, 2) == ZOIB_EIO);
    assert(f.sends == 9); /* release the one key already down */
    zoib_destroy(s);
}
