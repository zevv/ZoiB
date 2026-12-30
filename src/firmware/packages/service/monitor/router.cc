/* Z2 MIDI routing. The stock foreground RX entry receives every byte;
 * the parser passes unrelated traffic through to the original handler. */
#include "monitor.h"
#include "zoia.h"
#include "wire/zbytes.h"
#include "wire/zlink.h"
#include "wire/metrics.h"
#include "zpackage.h"

ZOIB_QUALITY(Quality::Good);

struct zmon_counts zmon_counts;

/* The package loader zero-fills the parser, registry and replay state. */
static struct zl_rx router_rx;
static zoib_midi_handler router_handlers[ZL_SERVICE_MASK + 1];
static uint8_t router_request[ZL_MAX_BODY - 2];
static uint8_t router_request_length;
static uint8_t router_reply[ZL_MAX_WIRE];
static unsigned router_reply_length;

static zoib_result router_subscribe(unsigned service, zoib_midi_handler handler)
{
    if (service > ZL_SERVICE_MASK || !handler) {
        return ZOIB_EINVAL;
    }
    if (router_handlers[service]) {
        return ZOIB_EBUSY;
    }

    router_handlers[service] = handler;
    return ZOIB_OK;
}

struct zoib_MIDI_v2 zoib_exports ZOIB_EXPORTS = { .subscribe = router_subscribe };

zoib_result zoib_init(const void *previous)
{
    if (previous) {
        return ZOIB_ENOTSUP;
    }
    zoib_result rv = router_subscribe(ZMON_SERVICE, zmon_command);
    return rv == ZOIB_OK ? router_subscribe(ZMET_SERVICE, zmet_command) : rv;
}

/* Enqueue only if the whole frame fits, leaving seven bytes of the usable
 * ring for real-time bytes forwarded from the interrupt. */
static int reply_fits(unsigned length)
{
    return ((fw_midi_tx_wr - fw_midi_tx_rd) & 127) + length <= 120;
}

static void router_send_reply(void)
{
    if (!reply_fits(router_reply_length)) {
        ++zmon_counts.drops;
        return;
    }

    fw_midi_tx(router_reply_length, router_reply);
}

/* Compare the complete decoded request, excluding CRC, before any handler
 * can change its payload. A cached reply can outlive a failed enqueue. */
static int router_is_retry(const uint8_t *body, unsigned length)
{
    if (!router_reply_length || length != router_request_length) {
        return 0;
    }
    for (unsigned i = 0; i < length; ++i) {
        if (body[i] != router_request[i]) {
            return 0;
        }
    }
    return 1;
}

static void router_frame(void)
{
    uint8_t *body = router_rx.buf;
    unsigned length;

    /* Count malformed bodies delivered by the parser, not interrupted or
     * overlong envelopes that it discards without delivering a body. */
    if (zl_body(body, router_rx.n, &length) != ZOIB_OK) {
        ++zmon_counts.errors;
        return;
    }
    if (body[0] & (ZL_REPLY | ZL_ERROR)) {
        return;
    }

    ++zmon_counts.frames;
    unsigned seq = body[1];
    if (seq && router_is_retry(body, length)) {
        router_send_reply();
        return;
    }

    router_reply_length = 0;
    if (seq) {
        memcpy(router_request, body, length);
        router_request_length = (uint8_t)length;
    }

    unsigned service = body[0] & ZL_SERVICE_MASK;
    zoib_midi_handler handler = router_handlers[service];
    unsigned reply_length = ZL_MAX_PAYLOAD + 1;   /* catch success without a length */
    uint8_t *payload = body + 2;
    /* No fire-and-forget resets and no new work between ACK and reboot.
     * Exact retries above can still replay the ACK without rearming. */
    int reset = service == ZMON_SERVICE && length >= 4 && payload[1] == ZMON_RESET;
    if (reset && !seq) return;
    zoib_result result;
    if (zmon_reset_pending() || (reset && !reply_fits(10))) { /* empty Z2 ACK */
        result = ZOIB_EBUSY;
    } else {
        result = handler ? handler(payload, length - 2, &reply_length) : ZOIB_ENOSERVICE;
    }
    if (!seq) {
        return;
    }

    if (result == ZOIB_OK) {
        if (reply_length > ZL_MAX_PAYLOAD) {
            result = ZOIB_EBADMSG;
        }
    } else if ((unsigned)result > 0xffffu) {
        result = ZOIB_EBADMSG;
    }

    body[0] = (uint8_t)(service | ZL_REPLY);
    if (result != ZOIB_OK) {
        body[0] |= ZL_ERROR;
        zput_le(payload, (unsigned)result, 2);
        reply_length = 2;
    }

    unsigned wire_length;
    if (zl_frame(router_reply, body, 2 + reply_length, &wire_length) != ZOIB_OK) {
        return;
    }
    router_reply_length = wire_length;
    router_send_reply();
}

extern "C" void hook_midi_rx(unsigned b);

ZHOOK_ENTRY(fw_midi_rx_byte, hook_midi_rx);

void hook_midi_rx(unsigned b)
{
    if (zl_rx_byte(&router_rx, b, fw_midi_rx_byte_orig)) {
        router_frame();
    }
}
