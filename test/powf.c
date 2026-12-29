/* POWF cache (powf.c), for those who change it: hits, misses, the call
 * past the last slot, the block hook, the arguments that bypass the table,
 * calls outside the audio level and the STATS reply. Stock powf is a fake
 * that records its calls; fw_ipend is a plain word. */
#include "test.h"
#include "zint.h"

#define AUDIO 0x8200u     /* IVG9 in the audio callback, IVG15 below it */
#define MAIN 0x8000u      /* the main loop at IVG15 */
#define NESTED 0x8220u    /* IVG5 above the audio level */
#define ONE 0x3f800000u   /* 1.0f */
#define TWO 0x40000000u   /* 2.0f */
#define HALF 0x3f000000u  /* 0.5f */

static uint32_t fw_ipend;
static unsigned stock_calls, old_calls;
static uint32_t stock_x, stock_y;

/* Any function of both arguments will do; the cache must return it. */
static uint32_t result(uint32_t x, uint32_t y)
{
    return x * 31u + y;
}

uint32_t powf_stock(uint32_t x, uint32_t y)
{
    ++stock_calls;
    stock_x = x;
    stock_y = y;
    return result(x, y);
}

static void old_target(void)
{
    ++old_calls;
}

#include "../src/firmware/packages/system/powf/powf.c"

static void setup(void *udata)
{
    (void)udata;
    memset(&cache, 0, sizeof cache);
    powf_next = old_target;
    fw_ipend = AUDIO;
    stock_calls = old_calls = 0;
    stock_x = stock_y = 0;
}

/* One call; checks the result and whether stock ran. */
static enum greatest_test_res call(uint32_t x, uint32_t y, unsigned stock)
{
    unsigned before = stock_calls;
    ASSERT_EQ_FMT(result(x, y), powf_entry(x, y), "%08x");
    ASSERT_EQ_FMT(before + stock, stock_calls, "%u");
    if (stock) {
        ASSERT_EQ_FMT(x, stock_x, "%08x");
        ASSERT_EQ_FMT(y, stock_y, "%08x");
    }
    PASS();
}

static enum greatest_test_res counters(uint32_t hits, uint32_t misses, uint32_t overflows, uint32_t bypass)
{
    ASSERT_EQ_FMT(hits, cache.hits, "%u");
    ASSERT_EQ_FMT(misses, cache.misses, "%u");
    ASSERT_EQ_FMT(overflows, cache.overflows, "%u");
    ASSERT_EQ_FMT(bypass, cache.bypass, "%u");
    PASS();
}

TEST repeated_call_hits(void)
{
    CHECK_CALL(call(TWO, HALF, 1));
    powf_block();
    for (int i = 0; i < 3; ++i) {
        CHECK_CALL(call(TWO, HALF, 0));
        powf_block();
    }
    CHECK_CALL(counters(3, 1, 0, 0));
    PASS();
}

TEST changed_argument_misses_once(void)
{
    CHECK_CALL(call(TWO, HALF, 1));
    powf_block();
    CHECK_CALL(call(ONE, HALF, 1));
    powf_block();
    CHECK_CALL(call(ONE, HALF, 0));
    powf_block();
    CHECK_CALL(call(ONE, TWO, 1));
    powf_block();
    CHECK_CALL(call(ONE, TWO, 0));
    CHECK_CALL(counters(2, 3, 0, 0));
    PASS();
}

TEST slot_by_position(void)
{
    CHECK_CALL(call(TWO, HALF, 1));
    CHECK_CALL(call(ONE, HALF, 1));
    powf_block();
    CHECK_CALL(call(ONE, HALF, 1)); /* the arguments of the second position, at the first */
    CHECK_CALL(call(TWO, HALF, 1));
    CHECK_CALL(counters(0, 4, 0, 0));
    PASS();
}

TEST call_past_last_slot(void)
{
    for (int round = 0; round < 2; ++round) {
        for (uint32_t i = 0; i < SLOTS; ++i) {
            CHECK_CALL(call(ONE + i, HALF, round == 0));
        }
        CHECK_CALL(call(TWO, HALF, 1));
        ASSERT_EQ_FMT((uint32_t)SLOTS, cache.cursor, "%u");
        powf_block();
    }
    CHECK_CALL(counters(SLOTS, SLOTS, 2, 0));
    PASS();
}

TEST block_hook(void)
{
    CHECK_CALL(call(TWO, HALF, 1));
    CHECK_CALL(call(ONE, HALF, 1));
    ASSERT_EQ_FMT(2u, cache.cursor, "%u");
    powf_block();
    ASSERT_EQ_FMT(0u, cache.cursor, "%u");
    ASSERT_EQ_FMT(1u, cache.blocks, "%u");
    ASSERT_EQ_FMT(1u, old_calls, "%u");
    PASS();
}

TEST bypass_arguments(void)
{
    static const uint32_t args[][2] = {
        { TWO, 0 },                    /* y = +0 */
        { TWO, 0x80000000u },          /* y = -0 */
        { 0, HALF },                   /* x = +0 */
        { 0x80000000u, HALF },         /* x = -0 */
        { 0xbf800000u, HALF },         /* x = -1 */
        { 0x7f800000u, HALF },         /* x = +inf */
        { TWO, 0x7f800000u },          /* y = +inf */
        { TWO, 0xff800000u },          /* y = -inf */
        { 0x7fc00000u, HALF },         /* x = NaN */
        { TWO, 0xffc00000u },          /* y = NaN */
    };
    const unsigned n = sizeof args / sizeof args[0];
    for (unsigned round = 0; round < 2; ++round) {
        for (unsigned i = 0; i < n; ++i) {
            CHECK_CALL(call(args[i][0], args[i][1], 1));
        }
        ASSERT_EQ_FMT(0u, cache.cursor, "%u");
        powf_block();
    }
    const struct cache empty = { .blocks = 2, .bypass = 2 * n };
    ASSERT_MEM_EQ(&empty, &cache, sizeof cache);
    PASS();
}

TEST outside_audio_level(void)
{
    CHECK_CALL(call(TWO, HALF, 1));
    const struct cache before = cache;
    static const uint32_t levels[] = { MAIN, NESTED };
    for (unsigned i = 0; i < sizeof levels / sizeof levels[0]; ++i) {
        fw_ipend = levels[i];
        CHECK_CALL(call(ONE, HALF, 1));
        CHECK_CALL(call(TWO, 0, 1));
        ASSERT_MEM_EQ(&before, &cache, sizeof cache);
    }
    PASS();
}

TEST stats_reply(void)
{
    CHECK_CALL(call(TWO, HALF, 1));
    CHECK_CALL(call(TWO, 0, 1));
    powf_block();
    CHECK_CALL(call(TWO, HALF, 0));
    for (uint32_t i = 1; i < SLOTS; ++i) {
        CHECK_CALL(call(ONE + i, HALF, 1));
    }
    CHECK_CALL(call(ONE, HALF, 1));

    uint8_t msg[ZL_MAX_PAYLOAD] = { ZPOWF_STATS };
    unsigned length = 0;
    ASSERT_RC(ZOIB_OK, powf_request(msg, 1, &length));
    ASSERT_EQ_FMT(ZPOWF_REPLY, length, "%u");
    const uint32_t want[] = { 1, 1, SLOTS, 1, 1 };
    for (unsigned i = 0; i < 5; ++i) {
        ASSERT_EQ_FMT(want[i], (uint32_t)zget_le(msg + 4 * i, 4), "%u");
    }
    msg[0] = ZPOWF_STATS;
    ASSERT_RC(ZOIB_EINVAL, powf_request(msg, 0, &length));
    ASSERT_RC(ZOIB_ENOTSUP, powf_request(msg, 2, &length));
    msg[0] = ZPOWF_STATS + 1;
    ASSERT_RC(ZOIB_ENOTSUP, powf_request(msg, 1, &length));
    PASS();
}

SUITE(powf_cache)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(repeated_call_hits);
    RUN_TEST(changed_argument_misses_once);
    RUN_TEST(slot_by_position);
    RUN_TEST(call_past_last_slot);
    RUN_TEST(block_hook);
    RUN_TEST(bypass_arguments);
    RUN_TEST(outside_audio_level);
    RUN_TEST(stats_reply);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(powf_cache);
    GREATEST_MAIN_END();
}
