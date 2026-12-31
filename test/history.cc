/* Multi-instance graphs on libzhost. The timeline is advanced exactly once
 * per block; consumers on either side of the writer must see the same data. */
#include <initializer_list>
#include <stdint.h>
#include <string.h>
#include "test.h"
#include "zfid.h"
#include "zhost.h"

namespace {
constexpr int B = ZOIA_BLOCK;
enum BufferJack { Input };
enum HeadJack { Time, Spread, Output, GainShape };
enum Mode { Delay, Sync };
static zinst_t *writer, *second, *early, *late, *transport;
static int32_t in[B], a[B], b[B];

static void teardown(void *)
{
    for (auto **p : {&writer, &second, &early, &late, &transport}) {
        zhost_destroy(*p);
        *p = nullptr;
    }
}

static greatest_test_res buffer(zinst_t **out, int size = 0, int id = 0)
{
    int opts[] = {id, size};
    ASSERT_RC(ZOIB_OK, zhost_create((int)Fid::Buffer, opts, 2, out));
    PASS();
}

static greatest_test_res head(zinst_t **out, Mode mode, int count = 1, int id = 0)
{
    int opts[] = {id, mode, count - 1};
    ASSERT_RC(ZOIB_OK, zhost_create((int)Fid::Head, opts, 3, out));
    if (mode == Delay) ASSERT_RC(ZOIB_OK, zhost_write_knob(*out, Time, 0));
    PASS();
}

/* Input is a one-based sample number so zero means unrecorded. */
static greatest_test_res block(int index, int gain = 1)
{
    for (int i = 0; i < B; ++i) in[i] = gain * (index * B + i + 1);
    ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
    if (early) {
        ASSERT_RC(ZOIB_OK, zhost_process(early));
        ASSERT_RC(ZOIB_OK, zhost_read_audio(early, Output, a, B));
    }
    if (transport) ASSERT_RC(ZOIB_OK, zhost_process(transport));
    if (writer) {
        ASSERT_RC(ZOIB_OK, zhost_write_audio(writer, Input, in, B));
        ASSERT_RC(ZOIB_OK, zhost_process(writer));
    }
    if (second) ASSERT_RC(ZOIB_OK, zhost_process(second));
    if (late) {
        ASSERT_RC(ZOIB_OK, zhost_process(late));
        ASSERT_RC(ZOIB_OK, zhost_read_audio(late, Output, b, B));
    }
    PASS();
}

TEST extreme_delays_survive_ring_wrap(int size, int capacity)
{
    CHECK_CALL(buffer(&writer, size));
    CHECK_CALL(head(&early, Delay));
    CHECK_CALL(head(&late, Delay));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(late, Time, 65535));
    for (int n = 0; n < capacity / B + 5; ++n) {
        CHECK_CALL(block(n));
        for (int i = 0; i < B; ++i) {
            int t = n * B + i + 1;
            ASSERT_EQ(n ? t - B : 0, n % 2 ? b[i] : a[i]);
            ASSERT_EQ(t > capacity ? t - capacity : 0, n % 2 ? a[i] : b[i]);
        }
        /* Swap callback order, not controls. */
        zinst_t *tmp = early;
        early = late;
        late = tmp;
    }
    PASS();
}

TEST duplicate_dispatch_gap_conflict_and_recreation(void)
{
    CHECK_CALL(head(&early, Delay));
    CHECK_CALL(head(&late, Delay));
    CHECK_CALL(block(0));
    ASSERT_EQ(0, a[0]);
    CHECK_CALL(buffer(&writer));
    CHECK_CALL(block(1));
    ASSERT_EQ(0, b[0]);
    ASSERT_RC(ZOIB_OK, zhost_process(early));
    ASSERT_RC(ZOIB_OK, zhost_process(writer));
    CHECK_CALL(block(2));
    ASSERT_EQ(B + 1, a[0]);
    ASSERT_EQ(a[0], b[0]);
    CHECK_CALL(buffer(&second));
    CHECK_CALL(block(3));
    ASSERT_EQ(2 * B + 1, b[0]);
    CHECK_CALL(block(4));
    ASSERT_EQ(0, a[0]);
    ASSERT_EQ(0, b[0]);
    zhost_destroy(second);
    second = nullptr;
    CHECK_CALL(block(5));
    ASSERT_EQ(4 * B + 1, a[0]);
    ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
    CHECK_CALL(block(6));
    ASSERT_EQ(0, b[0]);
    zhost_destroy(writer);
    writer = nullptr;
    CHECK_CALL(buffer(&writer));
    CHECK_CALL(block(7));
    ASSERT_EQ(0, a[0]);
    ASSERT_EQ(0, b[0]);
    CHECK_CALL(block(8));
    ASSERT_EQ(7 * B + 1, b[0]);
    PASS();
}

TEST fractional_delay_and_control_ramp(void)
{
    CHECK_CALL(buffer(&writer));
    CHECK_CALL(head(&early, Delay));
    /* 4800 * 3 / 128 = 112.5 samples. */
    ASSERT_RC(ZOIB_OK, zhost_write_knob(early, Time, 1536));
    for (int n = 0; n < 4; ++n) CHECK_CALL(block(n, 128));
    for (int i = 0; i < B; ++i) ASSERT_EQ((3 * B + i + 1) * 128 - 14400, a[i]);
    ASSERT_RC(ZOIB_OK, zhost_write_knob(early, Time, 2048));
    CHECK_CALL(block(4, 128));
    for (int i = 0; i < B; ++i) ASSERT_EQ((4 * B + i + 1) * 128 - 14400 - i * 75, a[i]);
    CHECK_CALL(block(5, 128));
    ASSERT_EQ((5 * B + 1 - 150) * 128, a[0]);
    PASS();
}

TEST sync_uses_named_tempo_and_rejects_excess_duration(void)
{
    CHECK_CALL(buffer(&writer));
    int meter[] = {3, 1, 15};
    ASSERT_RC(ZOIB_OK, zhost_create((int)Fid::Transport, meter, 3, &transport));
    /* P, 1/32, 2 cycles/note: 48000*60/(66*16) samples. */
    int opts[] = {0, Sync, 0, 15, 6, 1, 0};
    ASSERT_RC(ZOIB_OK, zhost_create((int)Fid::Head, opts, 7, &early));
    opts[4] = 0;
    ASSERT_RC(ZOIB_OK, zhost_create((int)Fid::Head, opts, 7, &late));
    for (int n = 0; n <= 80; ++n) CHECK_CALL(block(n, 2048));
    ASSERT_IN_RANGE((80 * B + 1 - 48000. * 60 / (66 * 16)) * 2048, a[0], 1);
    ASSERT_EQ(0, b[0]);
    zhost_destroy(transport);
    transport = nullptr;
    CHECK_CALL(block(81));
    ASSERT_EQ(0, a[0]);
    PASS();
}

/* One impulse, five distinct echoes. Check actual output amplitudes, not
 * the mixer's intermediate Q15 coefficients. */
TEST gain_shapes_set_normalized_tap_levels(void)
{
    constexpr double levels[][5] = {
        {1, 1, 1, 1, 1},
        {5, 4, 3, 2, 1},
        {1, .707946, .501187, .354813, .251189},
        {1, .501187, .251189, .125893, .063096},
        {1, 2, 3, 4, 5},
        {.251189, .354813, .501187, .707946, 1},
        {.063096, .125893, .251189, .501187, 1},
        {1, 2, 3, 2, 1},
        {3, 2, 1, 2, 3},
    };
    CHECK_CALL(buffer(&writer));
    CHECK_CALL(head(&early, Delay, 5));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(early, Time, 16384));   /* 1200 */
    ASSERT_RC(ZOIB_OK, zhost_write_knob(early, Spread, 32768)); /* +450/tap */
    for (int shape = 0; shape < 9; ++shape) {
        ASSERT_RC(ZOIB_OK, zhost_write_knob(early, GainShape, shape == 8 ? 65535 : shape * 8192));
        double sum = 0;
        for (double gain : levels[shape]) sum += gain;
        int tap = 0;
        for (int n = 0; n < 50; ++n) {
            memset(in, 0, sizeof in);
            if (!n) in[0] = INT32_MAX;
            ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
            ASSERT_RC(ZOIB_OK, zhost_write_audio(writer, Input, in, B));
            ASSERT_RC(ZOIB_OK, zhost_process(writer));
            ASSERT_RC(ZOIB_OK, zhost_process(early));
            ASSERT_RC(ZOIB_OK, zhost_read_audio(early, Output, a, B));
            for (int i = 0; i < B; ++i) {
                if (n * B + i == 1200 + tap * 450) {
                    ASSERT_IN_RANGE(levels[shape][tap] / sum, a[i] / (double)INT32_MAX, .00005);
                    ++tap;
                } else ASSERT_EQ(0, a[i]);
            }
        }
        ASSERT_EQ(5, tap);
    }
    PASS();
}

TEST gain_cv_slews_over_one_block(void)
{
    CHECK_CALL(buffer(&writer));
    CHECK_CALL(head(&early, Delay, 2));
    CHECK_CALL(head(&late, Delay));
    int present;
    ASSERT_RC(ZOIB_OK, zhost_has_jack(late, GainShape, &present));
    ASSERT_EQ(0, present);
    ASSERT_RC(ZOIB_OK, zhost_write_knob(early, Spread, 1024));
    constexpr int gain = 1 << 20;
    constexpr int difference = (4800 - B) / 64 * gain; /* second tap trails by 74 samples */
    for (int n = 0; n < 4; ++n) CHECK_CALL(block(n, gain));
    ASSERT_EQ(difference / 2, b[0] - a[0]);
    ASSERT_RC(ZOIB_OK, zhost_write_cv(early, GainShape, 0x40000000)); /* linear up */
    CHECK_CALL(block(4, gain));
    for (int i = 0; i < B; ++i) {
        ASSERT_EQ((3 * B + i + 1) * gain, b[i]);
        ASSERT_IN_RANGE(.5 + (i + 1) / (6. * B), (b[i] - a[i]) / (double)difference, .00005);
    }
    CHECK_CALL(block(5, gain));
    ASSERT_IN_RANGE(2. / 3, (b[0] - a[0]) / (double)difference, .00005);
    PASS();
}

TEST coincident_taps_keep_both_rails_for_all_shapes(void)
{
    CHECK_CALL(buffer(&writer));
    CHECK_CALL(head(&early, Delay, 8));
    for (int i = 0; i < B; ++i) in[i] = i % 2 ? INT32_MIN : INT32_MAX;
    ASSERT_RC(ZOIB_OK, zhost_write_audio(writer, Input, in, B));
    for (int k = 0; k < 18; ++k) {
        int shape = k / 2;
        ASSERT_RC(ZOIB_OK, zhost_write_knob(early, GainShape, shape == 8 ? 65535 : shape * 8192));
        ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
        ASSERT_RC(ZOIB_OK, zhost_process(early));
        ASSERT_RC(ZOIB_OK, zhost_process(writer));
        ASSERT_RC(ZOIB_OK, zhost_read_audio(early, Output, a, B));
        if (k) ASSERT_EQ(0, memcmp(in, a, sizeof in));
    }
    PASS();
}

TEST grouped_taps_are_normalized_and_isolated(void)
{
    CHECK_CALL(buffer(&writer, 0, 15));
    CHECK_CALL(buffer(&second));
    CHECK_CALL(head(&early, Delay, 8, 15));
    CHECK_CALL(head(&late, Delay, 2, 15));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(late, Spread, 65535));
    for (int n = 0; n <= 80; ++n) CHECK_CALL(block(n, 2));
    for (int i = 0; i < B; ++i) {
        ASSERT_EQ(2 * (79 * B + i + 1), a[i]);
        ASSERT_EQ(a[i] - (4800 - B), b[i]);
    }
    PASS();
}
} // namespace

SUITE(history)
{
    SET_TEARDOWN(teardown, nullptr);
    RUN_TESTp(extreme_delays_survive_ring_wrap, 0, 4800);
    RUN_TESTp(extreme_delays_survive_ring_wrap, 5, 768000);
    RUN_TEST(duplicate_dispatch_gap_conflict_and_recreation);
    RUN_TEST(fractional_delay_and_control_ramp);
    RUN_TEST(sync_uses_named_tempo_and_rejects_excess_duration);
    RUN_TEST(grouped_taps_are_normalized_and_isolated);
    RUN_TEST(gain_shapes_set_normalized_tap_levels);
    RUN_TEST(gain_cv_slews_over_one_block);
    RUN_TEST(coincident_taps_keep_both_rails_for_all_shapes);
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(history);
    GREATEST_MAIN_END();
}
