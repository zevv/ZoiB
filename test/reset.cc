/* SDK reset over native Z2 loopback. SDK delays advance the mock scheduler;
 * outcome selects the simulated reboot result. */
#include <assert.h>
#include "internal.h"
#include "zoia.h"
#include "test.h"
#include "fake/transfer.h"
#include "stock/monitor.h"
#include "stock/sd_busy.h"
#include "stock/modules.h"
#include "../src/firmware/packages/service/monitor/router.cc"
#include "../src/firmware/packages/service/monitor/zmon.cc"
#include "../src/firmware/packages/service/monitor/metrics.cc"

const zinfo_t zoib_info = {};
static unsigned sends, arms, lost;
static uint64_t time_ms, ready_ms;
enum class Outcome { Restart, Veto, RomError, Offline };
static Outcome outcome;

static struct zsched_work *pending;
static uint64_t ticks(void) { return zsched_ms(time_ms); }
static zoib_result arm(struct zsched_work *w, uint64_t deadline)
{
    assert(!pending && deadline > ticks());
    ++arms;
    pending = w;
    w->link = &pending;
    w->deadline = deadline;
    return ZOIB_OK;
}

static zoib_result now(void *ctx, uint64_t *v) { (void)ctx; *v = time_ms; return ZOIB_OK; }
static zoib_result delay(void *ctx, unsigned ms)
{
    (void)ctx;
    time_ms += ms;
    if (pending && ticks() >= pending->deadline) {
        struct zsched_work *w = pending;
        pending = nullptr;
        w->link = nullptr;
        fw_fs_dirty = outcome == Outcome::Veto;
        w->run(w);
        fw_fs_dirty = 0;
        if (outcome == Outcome::Restart || outcome == Outcome::Offline) {
            reset_result = ZOIB_OK; /* New boot's BSS. */
            router_reply_length = 0;
            /* Hardware was still unavailable at the former 10 s cutoff. */
            ready_ms = outcome == Outcome::Restart ? time_ms + 11500 : UINT64_MAX;
        }
    }
    return ZOIB_OK;
}

static zoib_result send_frame(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    ++sends;
    midi_length = 0;
    if (time_ms < ready_ms) return ZOIB_OK;
    for (size_t i = 0; i < n; ++i) hook_midi_rx(p[i]);
    return ZOIB_OK;
}
static zoib_result receive(void *ctx, uint8_t *p, size_t capacity, unsigned ms, size_t *n)
{
    (void)ctx;
    if (lost || !midi_length) {
        if (lost) --lost;
        time_ms += ms;
        return ZOIB_ETIMEDOUT;
    }
    assert(midi_length <= capacity);
    memcpy(p, midi_reply, midi_length);
    *n = midi_length;
    midi_length = 0;
    return ZOIB_OK;
}

static const struct zoib_io io = { .send = send_frame, .receive = receive, .monotonic_ms = now, .delay_ms = delay };
static const struct zoib_SCHED_v1 sched = { .now = ticks, .arm_at = arm };
static zoib_session *s;

/* A fresh boot: the package loader zero-fills the service state. */
static void setup(void *udata)
{
    (void)udata;
    stock_monitor_reset();
    stock_sd_busy_reset();
    sends = arms = lost = 0;
    time_ms = ready_ms = 0;
    outcome = Outcome::Restart;
    pending = nullptr;
    memset(&zmon_counts, 0, sizeof zmon_counts);
    memset(&router_rx, 0, sizeof router_rx);
    memset(router_handlers, 0, sizeof router_handlers);
    router_request_length = 0;
    router_reply_length = 0;
    reset_result = ZOIB_OK;
    reset_work = { .run = reboot };
    zmon_buffered = 0;
    zmon_continuation = 0;
    zmon.sched = &sched;
    s = nullptr;
}

static void teardown(void *udata)
{
    (void)udata;
    zoib_destroy(s);
}

/* One reset cycle. Each stage names the state it ends in; replay(s) leaves
 * the state that the tests of stage s start from. */
enum class ResetStage {
    Booted,         /* monitor registered, session open */
    ResetPending,  /* the reply to an accepted reset was lost; the reset stays armed */
    Vetoed,         /* card activity vetoed the reboot */
    RomFailed,     /* the ROM refused the next reboot */
    Restarted,      /* a reset that waited for the restart */
};

static enum greatest_test_res run_stage(ResetStage stage)
{
    switch (stage) {
    case ResetStage::Booted:
        ASSERT_RC(ZOIB_OK, zoib_init(nullptr));
        ASSERT_RC(ZOIB_OK, zoib_create(&io, 500, 5, &s));
        break;
    case ResetStage::ResetPending:
        lost = 1;
        sends = 0;
        ASSERT_RC(ZOIB_ETIMEDOUT, zoib_reset(s));
        break;
    case ResetStage::Vetoed:
        ASSERT_RC(ZOIB_EBUSY, zoib_ping(s));
        outcome = Outcome::Veto;
        (void)delay(nullptr, 250);
        break;
    case ResetStage::RomFailed:
        ASSERT_RC(ZOIB_EBUSY, zoib_reset(s));
        outcome = Outcome::RomError;
        ASSERT_RC(ZOIB_EIO, zoib_reset(s));
        break;
    case ResetStage::Restarted:
        outcome = Outcome::Restart;
        sends = 0;
        ASSERT_RC(ZOIB_OK, zoib_reset(s));
        break;
    }
    PASS();
}

/* Run every stage up to and including last. */
static enum greatest_test_res replay(ResetStage last)
{
    for (int i = (int)ResetStage::Booted; i <= (int)last; ++i) CHECK_CALL(run_stage((ResetStage)i));
    PASS();
}

TEST reset_without_session_is_invalid(void)
{
    CHECK_CALL(replay(ResetStage::Booted));
    ASSERT_RC(ZOIB_EINVAL, zoib_reset(nullptr));
    PASS();
}

TEST raw_reset_frame_is_ignored(void)
{
    CHECK_CALL(replay(ResetStage::Booted));
    uint8_t body[10] = {ZMON_SERVICE, 0, ZMON_PROTO, ZMON_RESET};
    put32(body + 4, ZMON_RESET_KEY);
    uint8_t wire[ZL_MAX_WIRE];
    unsigned n;
    ASSERT_RC(ZOIB_OK, zl_frame(wire, body, 8, &n));
    (void)send_frame(nullptr, wire, n);
    ASSERT_EQ_FMT(0u, arms, "%u");
    ASSERT_EQ_FMT(0u, midi_length, "%u");
    PASS();
}

TEST reset_with_wrong_key_is_invalid(void)
{
    CHECK_CALL(replay(ResetStage::Booted));
    ASSERT_RC(ZOIB_EINVAL, request(s, ZMON_SERVICE, ZMON_PROTO, ZMON_RESET, "oops", 4, nullptr));
    PASS();
}

TEST reset_during_card_activity_is_busy(void)
{
    CHECK_CALL(replay(ResetStage::Booted));
    fw_fs_busy = 1;
    ASSERT_RC(ZOIB_EBUSY, zoib_reset(s));
    ASSERT_EQ_FMT(0u, arms, "%u");
    PASS();
}

TEST reset_with_full_tx_ring_times_out(void)
{
    CHECK_CALL(replay(ResetStage::Booted));
    fw_midi_tx_wr = 120;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_reset(s));
    ASSERT_EQ_FMT(0u, arms, "%u");
    PASS();
}

TEST lost_reset_reply_is_not_resent(void)
{
    CHECK_CALL(replay(ResetStage::Booted));
    lost = 1;
    sends = 0;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_reset(s));
    ASSERT_EQ_FMT(1u, sends, "%u");
    ASSERT_EQ_FMT(1u, arms, "%u");
    PASS();
}

TEST ping_during_pending_reset_is_busy(void)
{
    CHECK_CALL(replay(ResetStage::ResetPending));
    ASSERT_RC(ZOIB_EBUSY, zoib_ping(s));
    PASS();
}

TEST card_activity_vetoes_reboot(void)
{
    CHECK_CALL(replay(ResetStage::Vetoed));
    ASSERT_EQ_FMT(0u, boots, "%u");
    ASSERT_RC(ZOIB_EBUSY, reset_result);
    PASS();
}

TEST reset_after_veto_rearms(void)
{
    CHECK_CALL(replay(ResetStage::Vetoed));
    ASSERT_RC(ZOIB_EBUSY, zoib_reset(s));
    ASSERT_EQ_FMT(0u, boots, "%u");
    ASSERT_EQ_FMT(2u, arms, "%u");
    PASS();
}

TEST rom_error_reports_io(void)
{
    CHECK_CALL(replay(ResetStage::Vetoed));
    ASSERT_RC(ZOIB_EBUSY, zoib_reset(s));
    outcome = Outcome::RomError;
    ASSERT_RC(ZOIB_EIO, zoib_reset(s));
    ASSERT_EQ_FMT(1u, boots, "%u");
    PASS();
}

TEST reset_waits_for_restart(void)
{
    CHECK_CALL(replay(ResetStage::RomFailed));
    outcome = Outcome::Restart;
    sends = 0;
    ASSERT_RC(ZOIB_OK, zoib_reset(s));
    ASSERT(time_ms >= ready_ms);
    ASSERT_EQ_FMT(2u, boots, "%u");
    ASSERT_EQ_FMT(4u, arms, "%u");
    PASS();
}

TEST requests_after_restart_still_retry(void)
{
    CHECK_CALL(replay(ResetStage::Restarted));
    lost = 2;
    ASSERT_RC(ZOIB_OK, zoib_ping(s)); /* Ordinary requests still retry. */
    PASS();
}

TEST offline_reset_times_out_after_30s(void)
{
    CHECK_CALL(replay(ResetStage::Restarted));
    lost = 2;
    ASSERT_RC(ZOIB_OK, zoib_ping(s));
    outcome = Outcome::Offline;
    uint64_t start = time_ms;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_reset(s));
    ASSERT_EQ_FMT(3u, boots, "%u");
    ASSERT_EQ_FMT(5u, arms, "%u");
    ASSERT_GTE(time_ms - start, (uint64_t)30000);
    ASSERT_LT(time_ms - start, (uint64_t)30750);
    PASS();
}

SUITE(guards)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(reset_without_session_is_invalid);
    RUN_TEST(raw_reset_frame_is_ignored);
    RUN_TEST(reset_with_wrong_key_is_invalid);
    RUN_TEST(reset_during_card_activity_is_busy);
    RUN_TEST(reset_with_full_tx_ring_times_out);
}

SUITE(reboot_cycle)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(lost_reset_reply_is_not_resent);
    RUN_TEST(ping_during_pending_reset_is_busy);
    RUN_TEST(card_activity_vetoes_reboot);
    RUN_TEST(reset_after_veto_rearms);
    RUN_TEST(rom_error_reports_io);
    RUN_TEST(reset_waits_for_restart);
    RUN_TEST(requests_after_restart_still_retry);
    RUN_TEST(offline_reset_times_out_after_30s);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(guards);
    RUN_SUITE(reboot_cycle);
    GREATEST_MAIN_END();
}
