/* Native Z2 loopback, with the ROM, scheduler and stock hardware stubbed.
 * cc -std=c11 -DZOIB_HOST -ffunction-sections -Wl,--gc-sections -Isrc/shared \
 *   -Isrc/firmware/include -Isrc/firmware/native -Isrc/host/libzoib/include \
 *   -Isrc/host/libzoib test/reset.c src/host/libzoib/{session,monitor}.c \
 *   src/shared/wire/zlink.c -o /tmp/reset-test && /tmp/reset-test
 */
#include <assert.h>
#include "internal.h"
#include "zoia.h"

static unsigned fw_midi_tx_wr, fw_midi_tx_rd, fw_fs_busy, fw_fs_dirty;
static unsigned fw_sd_request, fw_sd_watchdog, fw_dma4_irq_status;
static const unsigned *fw_sd_queue;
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

int main(void)
{
    const struct zoib_io io = { .send = send_frame, .receive = receive, .monotonic_ms = now, .delay_ms = delay };
    const struct zoib_SCHED_v1 sched = { .now = ticks, .arm_at = arm };
    zmon.sched = &sched;
    assert(zoib_init(NULL) == ZOIB_OK);
    zoib_session *s;
    assert(zoib_create(&io, 500, 5, &s) == ZOIB_OK);
    assert(zoib_reset(NULL) == ZOIB_EINVAL);
    uint8_t body[10] = {ZMON_SERVICE, 0, ZMON_PROTO, ZMON_RESET};
    put32(body + 4, ZMON_RESET_KEY);
    uint8_t wire[ZL_MAX_WIRE];
    unsigned n;
    assert(zl_frame(wire, body, 8, &n) == ZOIB_OK);
    send_frame(NULL, wire, n);
    assert(!arms && !length);
    assert(request(s, ZMON_SERVICE, ZMON_PROTO, ZMON_RESET, "oops", 4, NULL) == ZOIB_EINVAL);
    fw_fs_busy = 1;
    assert(zoib_reset(s) == ZOIB_EBUSY && !arms);
    fw_fs_busy = 0;
    fw_midi_tx_wr = 120;
    assert(zoib_reset(s) == ZOIB_ETIMEDOUT && !arms);
    fw_midi_tx_wr = 0;
    lost = 1;
    sends = 0;
    assert(zoib_reset(s) == ZOIB_ETIMEDOUT && sends == 1 && arms == 1);
    assert(zoib_ping(s) == ZOIB_EBUSY);
    outcome = VETO;
    delay(NULL, 250);
    assert(!boots && reset_result == ZOIB_EBUSY);
    assert(zoib_reset(s) == ZOIB_EBUSY && !boots && arms == 2);
    outcome = ROM_ERROR;
    assert(zoib_reset(s) == ZOIB_EIO && boots == 1);
    outcome = RESTART;
    sends = 0;
    assert(zoib_reset(s) == ZOIB_OK && time_ms >= ready_ms && boots == 2 && arms == 4);
    lost = 2;
    assert(zoib_ping(s) == ZOIB_OK); /* Ordinary requests still retry. */
    outcome = OFFLINE;
    uint64_t start = time_ms;
    assert(zoib_reset(s) == ZOIB_ETIMEDOUT && boots == 3 && arms == 5);
    assert(time_ms - start >= 30000 && time_ms - start < 30750);
    zoib_destroy(s);
}
