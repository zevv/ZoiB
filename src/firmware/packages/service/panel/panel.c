/* Optional PANEL service: bounded, read-only views of stock panel buffers. */
#ifndef ZOIB_HOST
#include "zoia.h"
#endif
#include "wire/zlink.h"
#include "zmon.h"
#include "zpackage.h"
#include "wire/panel.h"

ZOIB_QUALITY(ZOIB_BAD);

#ifdef ZOIB_HOST
extern const uint8_t fw_led_txbuf[ZPANEL_LED_BYTES];
/* Substitute the target bytes, not an array of native function pointers. */
extern const uint8_t fw_ui_handlers[ZPANEL_HANDLER_BYTES];
extern const uint8_t fw_display_txbuf[ZPANEL_DISPLAY_BYTES];
#endif

ZOIB_ASSERT(sizeof fw_led_txbuf == ZPANEL_LED_BYTES, panel_led_extent);
ZOIB_ASSERT(sizeof fw_ui_handlers == ZPANEL_HANDLER_BYTES, panel_handler_extent);
ZOIB_ASSERT(sizeof fw_display_txbuf == ZPANEL_DISPLAY_BYTES, panel_display_extent);
ZOIB_ASSERT(ZPANEL_MAX <= ZL_MAX_PAYLOAD, panel_reply_fit);

const struct zoib_MIDI_v2 *zpanel_midi ZOIB_IMPORTS;

/* Keep these address words in DATA, not a compiler-generated TEXT table. */
static const struct panel_view {
    const volatile uint8_t *base;
    unsigned extent;
} views[] __attribute__((section(".data.zpanel_views"))) = {
    [ZPANEL_LEDS] = {fw_led_txbuf, ZPANEL_LED_BYTES},
    [ZPANEL_HANDLERS] = {(const volatile uint8_t *)fw_ui_handlers, ZPANEL_HANDLER_BYTES},
    [ZPANEL_DISPLAY] = {fw_display_txbuf, ZPANEL_DISPLAY_BYTES},
};

static zoib_result panel_request(uint8_t *payload, unsigned length,
                                 unsigned *reply_length)
{
    if (!length) {
        return ZOIB_EINVAL;
    }
    if (payload[0] != ZPANEL_PROTO) {
        return ZOIB_EVERSION;
    }
    if (length != 4) {
        return ZOIB_EINVAL;
    }

    unsigned view = payload[1];
    unsigned offset = payload[2];
    unsigned count = payload[3];
    if (!count || count > ZPANEL_MAX) {
        return ZOIB_EINVAL;
    }
    if (view < ZPANEL_LEDS || view > ZPANEL_DISPLAY) {
        return ZOIB_ENOTSUP;
    }
    if (offset + count > views[view].extent) {
        return ZOIB_EINVAL;
    }

    const volatile uint8_t *source = views[view].base + offset;
    for (unsigned i = 0; i < count; ++i) {
        payload[i] = source[i];
    }
    *reply_length = count;
    return ZOIB_OK;
}

zoib_result zoib_init(const void *previous)
{
    if (previous) {
        return ZOIB_ENOTSUP;
    }

    return zpanel_midi->subscribe(ZPANEL_SERVICE, panel_request);
}
