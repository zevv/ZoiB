/* Native Z2 loopback, with the ROM, scheduler and stock hardware stubbed. */
#include <assert.h>
#include "internal.h"
#include "zoia.h"
#include "test.h"
#include "stock/sd_busy.h"

static unsigned fw_midi_tx_wr, fw_midi_tx_rd;
static uint8_t reply[ZL_MAX_WIRE];
static unsigned length, sends, arms, boots, lost;
static uint64_t time_ms, ready_ms;
static enum { RESTART, VETO, ROM_ERROR, OFFLINE } outcome;
static void fw_midi_tx(unsigned n, const uint8_t *p) { memcpy(reply, p, n); length = n; }
static void fw_midi_rx_byte_orig(unsigned b) { (void)b; assert(0); }
static unsigned bfrom_SysControl(unsigned flags, void *p, void *q)
{
    assert(flags == 6 && !p && !q);
    ++boots;
    return 1;
}
#define ZHOOK_ENTRY(site, name)
#include "../src/firmware/packages/service/monitor/router.c"
#include "../src/firmware/packages/service/monitor/zmon.c"
const zinfo_t zoib_info = {0};
int zsd_test_inflate_init(struct ztransfer_stream *s) { (void)s; return -1; }
int zsd_test_inflate(struct ztransfer_stream *s, int i) { (void)s; (void)i; return -1; }
int zsd_test_inflate_end(struct ztransfer_stream *s) { (void)s; return -1; }
uint32_t zsd_test_adler(uint32_t a, const uint8_t *p, unsigned n) { (void)a; (void)p; (void)n; return 0; }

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
        pending = NULL;
        w->link = NULL;
        fw_fs_dirty = outcome == VETO;
        w->run(w);
        fw_fs_dirty = 0;
        if (outcome == RESTART || outcome == OFFLINE) {
            reset_result = ZOIB_OK; /* New boot's BSS. */
            router_reply_length = 0;
            /* Hardware was still unavailable at the former 10 s cutoff. */
            ready_ms = outcome == RESTART ? time_ms + 11500 : UINT64_MAX;
        }
    }
    return ZOIB_OK;
}

static zoib_result send_frame(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    ++sends;
    length = 0;
    if (time_ms < ready_ms) return ZOIB_OK;
    for (size_t i = 0; i < n; ++i) hook_midi_rx(p[i]);
    return ZOIB_OK;
}
static zoib_result receive(void *ctx, uint8_t *p, size_t capacity, unsigned ms, size_t *n)
{
    (void)ctx;
    if (lost || !length) {
        if (lost) --lost;
        time_ms += ms;
        return ZOIB_ETIMEDOUT;
    }
    assert(length <= capacity);
    memcpy(p, reply, length);
    *n = length;
    length = 0;
    return ZOIB_OK;
}

static const struct zoib_io io = { .send = send_frame, .receive = receive, .monotonic_ms = now, .delay_ms = delay };
static const struct zoib_SCHED_v1 sched = { .now = ticks, .arm_at = arm };
static zoib_session *s;

/* A fresh boot: the package loader zero-fills the service state. */
static void setup(void *udata)
{
    (void)udata;
    fw_midi_tx_wr = fw_midi_tx_rd = 0;
    stock_sd_busy_reset();
    length = sends = arms = boots = lost = 0;
    time_ms = ready_ms = 0;
    outcome = RESTART;
    pending = NULL;
    memset(&zmon_counts, 0, sizeof zmon_counts);
    memset(&router_rx, 0, sizeof router_rx);
    memset(router_handlers, 0, sizeof router_handlers);
    router_request_length = 0;
    router_reply_length = 0;
    reset_result = ZOIB_OK;
    reset_work = (struct zsched_work){ .run = reboot };
    zmon_buffered = 0;
    zmon_continuation = 0;
    zmon.sched = &sched;
    s = NULL;
}

static void teardown(void *udata)
{
    (void)udata;
    zoib_destroy(s);
}

static enum greatest_test_res boot(void)
{
    ASSERT_RC(ZOIB_OK, zoib_init(NULL));
    ASSERT_RC(ZOIB_OK, zoib_create(&io, 500, 5, &s));
    PASS();
}

/* The reply to an accepted reset is lost; the reset stays armed. */
static enum greatest_test_res pending_reset(void)
{
    CHECK_CALL(boot());
    lost = 1;
    sends = 0;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_reset(s));
    ASSERT_EQ_FMT(1u, sends, "%u");
    ASSERT_EQ_FMT(1u, arms, "%u");
    PASS();
}

static enum greatest_test_res vetoed_reset(void)
{
    CHECK_CALL(pending_reset());
    ASSERT_RC(ZOIB_EBUSY, zoib_ping(s));
    outcome = VETO;
    delay(NULL, 250);
    PASS();
}

static enum greatest_test_res rom_error(void)
{
    CHECK_CALL(vetoed_reset());
    ASSERT_RC(ZOIB_EBUSY, zoib_reset(s));
    outcome = ROM_ERROR;
    ASSERT_RC(ZOIB_EIO, zoib_reset(s));
    PASS();
}

static enum greatest_test_res restarted(void)
{
    CHECK_CALL(rom_error());
    outcome = RESTART;
    sends = 0;
    ASSERT_RC(ZOIB_OK, zoib_reset(s));
    PASS();
}

TEST monitor_registers(void)
{
    ASSERT_RC(ZOIB_OK, zoib_init(NULL));
    PASS();
}

TEST session_opens(void)
{
    CHECK_CALL(boot());
    PASS();
}

TEST reset_without_session_is_invalid(void)
{
    CHECK_CALL(boot());
    ASSERT_RC(ZOIB_EINVAL, zoib_reset(NULL));
    PASS();
}

TEST raw_reset_frame_is_ignored(void)
{
    CHECK_CALL(boot());
    uint8_t body[10] = {ZMON_SERVICE, 0, ZMON_PROTO, ZMON_RESET};
    put32(body + 4, ZMON_RESET_KEY);
    uint8_t wire[ZL_MAX_WIRE];
    unsigned n;
    ASSERT_RC(ZOIB_OK, zl_frame(wire, body, 8, &n));
    send_frame(NULL, wire, n);
    ASSERT_EQ_FMT(0u, arms, "%u");
    ASSERT_EQ_FMT(0u, length, "%u");
    PASS();
}

TEST reset_with_wrong_key_is_invalid(void)
{
    CHECK_CALL(boot());
    ASSERT_RC(ZOIB_EINVAL, request(s, ZMON_SERVICE, ZMON_PROTO, ZMON_RESET, "oops", 4, NULL));
    PASS();
}

TEST reset_during_card_activity_is_busy(void)
{
    CHECK_CALL(boot());
    fw_fs_busy = 1;
    ASSERT_RC(ZOIB_EBUSY, zoib_reset(s));
    ASSERT_EQ_FMT(0u, arms, "%u");
    PASS();
}

TEST reset_with_full_tx_ring_times_out(void)
{
    CHECK_CALL(boot());
    fw_midi_tx_wr = 120;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_reset(s));
    ASSERT_EQ_FMT(0u, arms, "%u");
    PASS();
}

TEST lost_reset_reply_is_not_resent(void)
{
    CHECK_CALL(pending_reset());
    PASS();
}

TEST ping_during_pending_reset_is_busy(void)
{
    CHECK_CALL(pending_reset());
    ASSERT_RC(ZOIB_EBUSY, zoib_ping(s));
    PASS();
}

TEST card_activity_vetoes_reboot(void)
{
    CHECK_CALL(vetoed_reset());
    ASSERT_EQ_FMT(0u, boots, "%u");
    ASSERT_RC(ZOIB_EBUSY, reset_result);
    PASS();
}

TEST reset_after_veto_rearms(void)
{
    CHECK_CALL(vetoed_reset());
    ASSERT_RC(ZOIB_EBUSY, zoib_reset(s));
    ASSERT_EQ_FMT(0u, boots, "%u");
    ASSERT_EQ_FMT(2u, arms, "%u");
    PASS();
}

TEST rom_error_reports_io(void)
{
    CHECK_CALL(rom_error());
    ASSERT_EQ_FMT(1u, boots, "%u");
    PASS();
}

TEST reset_waits_for_restart(void)
{
    CHECK_CALL(restarted());
    ASSERT(time_ms >= ready_ms);
    ASSERT_EQ_FMT(2u, boots, "%u");
    ASSERT_EQ_FMT(4u, arms, "%u");
    PASS();
}

TEST requests_after_restart_still_retry(void)
{
    CHECK_CALL(restarted());
    lost = 2;
    ASSERT_RC(ZOIB_OK, zoib_ping(s)); /* Ordinary requests still retry. */
    PASS();
}

TEST offline_reset_times_out_after_30s(void)
{
    CHECK_CALL(restarted());
    lost = 2;
    ASSERT_RC(ZOIB_OK, zoib_ping(s));
    outcome = OFFLINE;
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
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(monitor_registers);
    RUN_TEST(session_opens);
    RUN_TEST(reset_without_session_is_invalid);
    RUN_TEST(raw_reset_frame_is_ignored);
    RUN_TEST(reset_with_wrong_key_is_invalid);
    RUN_TEST(reset_during_card_activity_is_busy);
    RUN_TEST(reset_with_full_tx_ring_times_out);
}

SUITE(reboot_cycle)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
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
