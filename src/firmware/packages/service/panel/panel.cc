/* Optional PANEL service: bounded stock views and display transfer history. */
#ifndef ZOIB_HOST
#include "zoia.h"
#endif
#include "wire/zlink.h"
#include "zmon.h"
#include "zpackage.h"
#include "wire/panel.h"
#include "wire/zbytes.h"

struct fw_i2c_transfer {
    uint32_t direction, address, bytes;
    const volatile uint8_t *data;
    uint32_t restart, last;
};
#ifndef ZOIB_HOST
ZOIB_ASSERT(sizeof(struct fw_i2c_transfer) == 24, i2c_descriptor);
#endif

ZOIB_QUALITY(Quality::Bad);

#ifdef ZOIB_HOST
extern const uint8_t fw_led_txbuf[ZPANEL_LED_BYTES];
/* Substitute the target bytes, not an array of native function pointers. */
extern const uint8_t fw_ui_handlers[ZPANEL_HANDLER_BYTES];
extern const uint8_t fw_display_txbuf[ZPANEL_DISPLAY_BYTES];
extern volatile struct fw_i2c_transfer fw_i2c_active;
extern volatile uint8_t fw_display_packet[300];
void fw_i2c_start(void);
#endif

ZOIB_ASSERT(sizeof fw_led_txbuf == ZPANEL_LED_BYTES, panel_led_extent);
ZOIB_ASSERT(sizeof fw_ui_handlers == ZPANEL_HANDLER_BYTES, panel_handler_extent);
ZOIB_ASSERT(sizeof fw_display_txbuf == ZPANEL_DISPLAY_BYTES, panel_display_extent);
ZOIB_ASSERT(ZPANEL_MAX <= ZL_MAX_PAYLOAD, panel_reply_fit);

const struct zoib_MIDI_v2 *zpanel_midi ZOIB_IMPORTS;
const struct zoib_COMMIT_v1 *zpanel_commit ZOIB_IMPORTS;

/* Keep these address words in DATA, not a compiler-generated TEXT table. */
static const struct panel_view {
    const volatile uint8_t *base;
    unsigned extent;
} views[] __attribute__((section(".data.zpanel_views"))) = {
    {}, {fw_led_txbuf, ZPANEL_LED_BYTES},
    {(const volatile uint8_t *)fw_ui_handlers, ZPANEL_HANDLER_BYTES},
    {fw_display_txbuf, ZPANEL_DISPLAY_BYTES},
};

/* Single core. Stock serialises dispatch (0x19524), including the IRQ at
 * 0x21446. Retire whole records BEFORE reuse and publish end AFTER copy.
 * The foreground reader can be interrupted, never the other way round. */
static volatile uint8_t history[ZPANEL_HISTORY];
static volatile uint32_t first, base, end;
static uint32_t last;

static int same_screen(const volatile uint8_t *p, unsigned bytes)
{
    if (first == end) return 0;
    for (unsigned i = 0; i < bytes; ++i) {
        /* Grid meter is already available through PATCHMID. */
        if (p[0] == 0x01 && (i == 36 || i == 37)) continue;
        if (history[(last + i) % ZPANEL_HISTORY] != p[i]) return 0;
    }
    return 1;
}

static void capture(const volatile uint8_t *p, unsigned bytes)
{
    uint32_t pos = end, oldest = first;
    if (bytes < 2 || bytes != 2u + p[1]) {
        end = pos + 1; base = pos + 1; first = pos + 1; /* Force a gap, even for a caught-up reader. */
        return;
    }
    unsigned cmd = p[0], n = p[1];
    if ((cmd == 0x02 && n == 2) || (cmd == 0x16 && (n == 1 || n == 4))) return;
    /* Only coalesce absolute writes. A repeated log line, text chunk or
     * scroll delta must reach the reader twice. */
    int redraw = zpanel_base(cmd, n);
    if ((redraw || (cmd == 0x18 && n == 17) || (cmd == 0x2d && n == 2) ||
         (cmd == 0x2e && n == 1)) && same_screen(p, bytes)) return;

    while (pos - oldest + bytes > ZPANEL_HISTORY) {
        oldest += 2u + history[(oldest + 1) % ZPANEL_HISTORY];
    }
    first = oldest;
    if (redraw) base = pos;
    else if (pos - base > pos - oldest) base = oldest;
    last = pos;
    for (unsigned i = 0; i < bytes; ++i) history[(pos + i) % ZPANEL_HISTORY] = p[i];
    end = pos + bytes;
}

/* The queue coalesces callbacks. Tap the resolved first transfer only. */
extern "C" void panel_i2c_start(void)
{
    if (fw_i2c_active.data == fw_display_packet && fw_i2c_active.address == 0x5f &&
        fw_i2c_active.direction == 2) {
        capture(fw_display_packet, fw_i2c_active.bytes);
    }
    fw_i2c_start();
}
#ifndef ZOIB_HOST
ZHOOK_CALL(fw_hook_i2c_first, fw_i2c_start, panel_i2c_start);
#endif

static zoib_result screen_read(uint8_t *p, unsigned length, unsigned *reply_length)
{
    uint32_t cursor = length == 2 ? 0 : zget_le(p + 2, 4);
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        uint32_t oldest = first, start = base, limit = end;
        uint32_t pos = length == 6 && limit - cursor <= limit - oldest ? cursor : start;
        unsigned n = limit - pos;
        if (n > ZPANEL_PAGE) n = ZPANEL_PAGE;
        for (unsigned i = 0; i < n; ++i) {
            p[ZPANEL_PAGE_HEADER + i] = history[(pos + i) % ZPANEL_HISTORY];
        }
        if (first == oldest) {
            zput_le(zput_le(p, pos, 4), limit - pos, 2);
            *reply_length = ZPANEL_PAGE_HEADER + n;
            return ZOIB_OK;
        }
    }
    return ZOIB_EBUSY;
}

static zoib_result panel_request(uint8_t *payload, unsigned length,
                                 unsigned *reply_length)
{
    if (!length) {
        return ZOIB_EINVAL;
    }
    if (payload[0] != ZPANEL_PROTO) {
        return ZOIB_EVERSION;
    }
    if ((length == 2 || length == 6) && payload[1] == ZPANEL_SCREEN) {
        return screen_read(payload, length, reply_length);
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

static zoib_result subscribe()
{
    return zpanel_midi->subscribe(ZPANEL_SERVICE, panel_request);
}

zoib_result zoib_init(const void *previous)
{
    if (previous) return ZOIB_ENOTSUP;
    return zpanel_commit->defer(subscribe);
}
