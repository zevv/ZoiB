/* SDK session (libzoib) timing and retries over a fake transport and clock. */
#include <assert.h>
#include <inttypes.h>
#include "zoib.h"
#include "test.h"

struct fake {
    uint64_t now;
    unsigned sends, reads;
    zoib_result clock_error, delay_error;
};

static zoib_result monotonic_ms(void *ctx, uint64_t *out)
{
    struct fake *f = (struct fake *)ctx;
    if (f->clock_error) return f->clock_error;
    *out = f->now;
    return ZOIB_OK;
}

static zoib_result delay_ms(void *ctx, unsigned ms)
{
    struct fake *f = (struct fake *)ctx;
    if (f->delay_error) return f->delay_error;
    f->now += ms;
    return ZOIB_OK;
}

static zoib_result transmit(void *ctx, const uint8_t *bytes, size_t size)
{
    struct fake *f = (struct fake *)ctx;
    assert(bytes && size);
    ++f->sends;
    return ZOIB_OK;
}

static zoib_result receive(void *ctx, uint8_t *bytes, size_t capacity, unsigned timeout,
                           size_t *received)
{
    struct fake *f = (struct fake *)ctx;
    assert(capacity);
    if (f->reads == 4) return ZOIB_EIO; /* a read past the last attempt */
    assert(timeout == (f->reads % 2 ? 3u : 7u));
    ++f->reads;
    f->now += timeout < 4 ? timeout : 4;
    bytes[0] = 0xfe; /* unrelated MIDI must not restart the deadline */
    *received = 1;
    return ZOIB_OK;
}

static struct fake f;
static struct zoib_io io;
static zoib_session *s;
static const uint8_t keys[] = { 1, 2 };

static void setup(void *udata)
{
    (void)udata;
    f = {};
    io = { &f, transmit, receive, monotonic_ms, delay_ms };
    s = nullptr;
}

static void teardown(void *udata)
{
    (void)udata;
    zoib_destroy(s);
}

static zoib_result create(void) { return zoib_create(&io, 7, 2, &s); }

TEST abi_version_matches_header(void)
{
    ASSERT_EQ_FMT(ZOIB_ABI_VERSION, zoib_abi_version(), "%u");
    PASS();
}

TEST create_requires_delay(void)
{
    io.delay_ms = nullptr;
    ASSERT_RC(ZOIB_EINVAL, create());
    PASS();
}

TEST create_requires_monotonic_clock(void)
{
    io.monotonic_ms = nullptr;
    ASSERT_RC(ZOIB_EINVAL, create());
    PASS();
}

TEST create_reports_clock_error(void)
{
    f.clock_error = ZOIB_EIO;
    ASSERT_RC(ZOIB_EIO, create());
    PASS();
}

TEST create_accepts_complete_io(void)
{
    ASSERT_RC(ZOIB_OK, create());
    PASS();
}

TEST ping_times_out_after_all_attempts(void)
{
    ASSERT_RC(ZOIB_OK, create());
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_ping(s));
    ASSERT_EQ_FMT(2u, f.sends, "%u");
    ASSERT_EQ_FMT(4u, f.reads, "%u");
    ASSERT_EQ_FMT((uint64_t)14, f.now, "%" PRIu64);
    PASS();
}

TEST ping_clock_timeout_is_not_receive_timeout(void)
{
    ASSERT_RC(ZOIB_OK, create());
    f.clock_error = ZOIB_ETIMEDOUT;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_ping(s));
    ASSERT_EQ_FMT(1u, f.sends, "%u");
    ASSERT_EQ_FMT(0u, f.reads, "%u"); /* not a receive timeout */
    PASS();
}

TEST panel_press_holds_and_releases_keys(void)
{
    ASSERT_RC(ZOIB_OK, create());
    ASSERT_RC(ZOIB_OK, zoib_panel_press(s, 1, keys, 2));
    ASSERT_EQ_FMT((uint64_t)20 + 110, f.now, "%" PRIu64);
    ASSERT_EQ_FMT(4u, f.sends, "%u");
    PASS();
}

TEST panel_press_delay_error_releases_pressed_key(void)
{
    ASSERT_RC(ZOIB_OK, create());
    f.delay_error = ZOIB_EIO;
    ASSERT_RC(ZOIB_EIO, zoib_panel_press(s, 1, keys, 2));
    ASSERT_EQ_FMT(2u, f.sends, "%u"); /* release the one key already down */
    PASS();
}

SUITE(create_session)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(abi_version_matches_header);
    RUN_TEST(create_requires_delay);
    RUN_TEST(create_requires_monotonic_clock);
    RUN_TEST(create_reports_clock_error);
    RUN_TEST(create_accepts_complete_io);
}

SUITE(ping)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(ping_times_out_after_all_attempts);
    RUN_TEST(ping_clock_timeout_is_not_receive_timeout);
}

SUITE(panel_press)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(panel_press_holds_and_releases_keys);
    RUN_TEST(panel_press_delay_error_releases_pressed_key);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(create_session);
    RUN_SUITE(ping);
    RUN_SUITE(panel_press);
    GREATEST_MAIN_END();
}
