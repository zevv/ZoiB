/* Host client for bounded, read-only panel views. */
#include "internal.h"
#include "wire/panel.h"

static zoib_result read_view(zoib_session *s, unsigned id, unsigned offset,
                             uint8_t *dst, unsigned length)
{
    unsigned extent;
    switch (id) {
    case ZPANEL_LEDS:
        extent = ZPANEL_LED_BYTES;
        break;
    case ZPANEL_HANDLERS:
        extent = ZPANEL_HANDLER_BYTES;
        break;
    default:
        return ZOIB_EINVAL;
    }
    if (!length || length > ZPANEL_MAX || offset >= extent || length > extent - offset) {
        return ZOIB_EINVAL;
    }
    uint8_t args[] = { (uint8_t)offset, (uint8_t)length };
    struct reply r;
    zoib_result rv = request(s, ZPANEL_SERVICE, ZPANEL_PROTO, id, args, sizeof args, &r);
    if (rv != ZOIB_OK) {
        return rv;
    }
    if (r.size != length) {
        return ZOIB_EBADMSG;
    }
    memcpy(dst, r.data, length);
    return ZOIB_OK;
}

zoib_result zoib_panel_snapshot(zoib_session *s, struct zoib_panel_state *out)
{
    if (!s || !out) {
        return ZOIB_EINVAL;
    }
    struct zoib_status status;
    zoib_result rv = zoib_status(s, &status);
    if (rv != ZOIB_OK) {
        return rv;
    }

    uint8_t leds[ZPANEL_LED_BYTES], handlers[ZPANEL_HANDLER_BYTES];
    rv = read_view(s, ZPANEL_LEDS, 0, leds, ZPANEL_MAX);
    if (rv != ZOIB_OK) {
        return rv;
    }
    rv = read_view(s, ZPANEL_LEDS, ZPANEL_MAX, leds + ZPANEL_MAX, sizeof leds - ZPANEL_MAX);
    if (rv != ZOIB_OK) {
        return rv;
    }
    rv = read_view(s, ZPANEL_HANDLERS, 0, handlers, sizeof handlers);
    if (rv != ZOIB_OK) {
        return rv;
    }

    out->version = status.version;
    out->mode = get16(leds);
    for (unsigned i = 0; i < sizeof out->leds / sizeof out->leds[0]; ++i) {
        out->leds[i].code = leds[2 + 2*i];
        out->leds[i].level = leds[3 + 2*i];
    }
    for (unsigned i = 0; i < sizeof out->handlers / sizeof out->handlers[0]; ++i) {
        out->handlers[i] = get32(handlers + 4*i);
    }
    return ZOIB_OK;
}
