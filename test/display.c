/* Native loopback: stock dispatch -> PANEL -> SDK -> CLI.
 * cc -std=c11 -DZOIB_HOST -Isrc/shared -Isrc/firmware/include \
 *    -Isrc/host/libzoib -Isrc/host/libzoib/include test/display.c \
 *    src/host/libzoib/panel.c src/host/zoib/{display,render}.c -o /tmp/display-test && /tmp/display-test
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include "internal.h"
#include "../src/host/zoib/display.h"
#include "../src/firmware/packages/service/panel/panel.c"

const uint8_t fw_led_txbuf[90] = {1, 0, 7, 8}, fw_ui_handlers[16] = {42}, fw_display_txbuf[114];
volatile struct fw_i2c_transfer fw_i2c_active;
volatile uint8_t fw_display_packet[300];
static unsigned starts, requests;
static enum { NORMAL, APPEND, OVERRUN, CORRUPT, ABSENT, LEGACY, LOCAL_ERROR } fault;

void fw_i2c_start(void) { ++starts; }
zoib_result zoib_status(zoib_session *s, struct zoib_status *out)
{
    (void)s;
    *out = (struct zoib_status){0};
    return ZOIB_OK;
}

static void dispatch(unsigned cmd, unsigned n)
{
    fw_display_packet[0] = cmd;
    fw_display_packet[1] = n;
    for (unsigned i = 0; i < n; ++i) fw_display_packet[2 + i] = cmd + i;
    fw_i2c_active.bytes = 2 + n;
    unsigned before = starts;
    panel_i2c_start();
    assert(starts == before + 1);
}

zoib_result request_with_origin(zoib_session *s, unsigned service, unsigned version, unsigned op,
                                const void *args, unsigned size, struct reply *r, bool *refused)
{
    (void)s;
    static uint8_t p[ZL_MAX_PAYLOAD];
    ++requests;
    assert(service == ZPANEL_SERVICE && size <= sizeof p - 2);
    if (fault == ABSENT || fault == LEGACY || fault == LOCAL_ERROR) {
        *refused = fault != LOCAL_ERROR;
        return fault == ABSENT ? ZOIB_ENOSERVICE : ZOIB_EINVAL;
    }
    p[0] = version;
    p[1] = op;
    if (size) memcpy(p + 2, args, size);
    r->data = p;
    zoib_result rc = panel_request(p, size + 2, &r->size);
    if (refused) *refused = rc != ZOIB_OK;
    if (fault == APPEND) dispatch(0x01, 38);
    if (fault == OVERRUN) {
        for (unsigned i = 0; i < 100; ++i) dispatch(0x19, 52);
        dispatch(0x15, 33);
    }
    if (fault == CORRUPT) p[ZPANEL_PAGE_HEADER + 1] = 255;
    fault = NORMAL;
    return rc;
}

static void expect(struct display_cursor *c, int gap, const char *commands)
{
    struct display_batch b;
    assert(display_read(NULL, c, &b) == ZOIB_OK && (b.kind == DISPLAY_GAP) == gap);
    for (unsigned i = 0; i < b.size; i += 2u + b.bytes[i + 1]) {
        assert(*commands && b.bytes[i] == (uint8_t)*commands++);
        for (unsigned j = 0; j < b.bytes[i + 1]; ++j) {
            assert(b.bytes[i + 2 + j] == (uint8_t)(b.bytes[i] + j));
        }
    }
    assert(!*commands);
}

static void menu_block(unsigned first)
{
    uint8_t p[] = {0x2c, 10, first, 0, 'a', '\n', 'b', '\n', 'c', '\n', 'd', 0};
    for (unsigned i = 4; i < sizeof p; i += 2) p[i] += first;
    capture(p, sizeof p);
}

static void select_row(unsigned index)
{
    capture((const uint8_t[]){0x2d, 2, index, 0}, 4);
}

static void scroll(void)
{
    struct display_watch w = { .session = (void *)&requests };
    FILE *f = tmpfile();
    int saved = dup(STDOUT_FILENO);
    assert(f && saved >= 0 && !fflush(stdout) && dup2(fileno(f), STDOUT_FILENO) >= 0);
    capture((const uint8_t[28]){0x2b, 26, 20, 0, 'L'}, 28);
    menu_block(0);
    menu_block(4);
    select_row(0);
    select_row(3);
    assert(display_poll(&w) == ZOIB_OK); /* Late attach, only the settled view. */
    menu_block(8);
    assert(display_poll(&w) == ZOIB_OK); /* Prefetch alone is invisible. */
    select_row(4);
    select_row(5);
    assert(display_poll(&w) == ZOIB_OK);
    menu_block(12);
    menu_block(16);
    select_row(17);
    select_row(19);
    assert(display_poll(&w) == ZOIB_OK);
    select_row(1); /* Row 17 has evicted row 1. Never print its label for row 1. */
    assert(display_poll(&w) == ZOIB_OK);
    menu_block(0);
    assert(display_poll(&w) == ZOIB_OK);
    /* The next menu opens partway down the list. Its cursor arrives in
     * the next poll: never report the prefetched first four rows. */
    capture((const uint8_t[28]){0x2b, 26, 12, 0, 'M'}, 28);
    menu_block(0);
    menu_block(4);
    assert(display_poll(&w) == ZOIB_OK);
    select_row(4);
    assert(display_poll(&w) == ZOIB_OK);
    struct display_batch snapshot;
    assert(display_read(NULL, &(struct display_cursor){0}, &snapshot) == ZOIB_OK);
    assert(display_snapshot(&w.screen, &snapshot) == ZOIB_OK);
    assert(display_poll(&w) == ZOIB_OK); /* No pending events from replay. */
    assert(!fflush(stdout) && dup2(saved, STDOUT_FILENO) >= 0);
    close(saved);
    rewind(f);
    static const char expected[] =
        "display list 20 \"L\"\n"
        "display rows 2 \"c\" \"d\" \"e\" \"f\"\ndisplay cursor 3 \"d\"\n"
        "display rows 3 \"d\" \"e\" \"f\" \"g\"\ndisplay cursor 4 \"e\"\n"
        "display rows 4 \"e\" \"f\" \"g\" \"h\"\ndisplay cursor 5 \"f\"\n"
        "display rows 16 \"q\" \"r\" \"s\" \"t\"\ndisplay cursor 17 \"r\"\n"
        "display cursor 19 \"t\"\ndisplay cursor 1\n"
        "display rows 0 \"a\" \"b\" \"c\" \"d\"\ndisplay cursor 1 \"b\"\n"
        "display list 12 \"M\"\n"
        "display rows 3 \"d\" \"e\" \"f\" \"g\"\ndisplay cursor 4 \"e\"\n";
    char actual[sizeof expected];
    assert(fread(actual, 1, sizeof actual, f) == sizeof expected - 1);
    assert(!memcmp(expected, actual, sizeof expected - 1));
    fclose(f);

    dispatch(0x07, 112);
    fault = OVERRUN;
    assert(display_poll(&w) == ZOIB_OK && w.session && w.cursor.active);
    fault = CORRUPT;
    assert(display_poll(&w) == ZOIB_EBADMSG && !w.session);
    unsigned before = requests;
    assert(display_poll(&w) == ZOIB_OK && requests == before);
}

static struct display_screen screen;
static char frame[BRAILLE_BYTES];

/* Fresh attachment, through the same bounded history as `panel`. */
static zoib_result render(void)
{
    struct display_cursor cursor = {0};
    struct display_batch batch;
    zoib_result rc = display_read(NULL, &cursor, &batch);
    if (rc == ZOIB_OK) rc = display_snapshot(&screen, &batch);
    if (rc != ZOIB_OK) return rc;
    rc = display_render(&screen, frame);
    if (rc != ZOIB_OK) return rc;
    const unsigned char *p = (const unsigned char *)frame;
    for (unsigned y = 0; y < 16; ++y) {
        for (unsigned x = 0; x < 64; ++x, p += 3) {
            assert(p[0] == 0xe2 && (p[1] & 0xfc) == 0xa0 && (p[2] & 0xc0) == 0x80);
        }
        assert(*p++ == '\n');
    }
    assert(p == (const unsigned char *)frame + sizeof frame);
    return ZOIB_OK;
}

static unsigned cell(unsigned x, unsigned y)
{
    const unsigned char *p = (const unsigned char *)frame + BRAILLE_STRIDE * y + 3 * x;
    return ((p[1] & 3) << 6) | (p[2] & 63);
}

static void braille(void)
{
    assert(display_snapshot(&screen, &(struct display_batch){.kind = DISPLAY_GAP}) == ZOIB_ESTALE);
    dispatch(0, 0);
    assert(render() == ZOIB_OK);
    for (unsigned i = 0; i < 16 * 64; ++i) assert(!cell(i % 64, i / 64));
    capture((const uint8_t[28]){0x2b, 26, 12, 0, 'M'}, 28);
    menu_block(0);
    select_row(4);
    assert(render() == ZOIB_ESTALE); /* No fabricated labels. */
    menu_block(4);
    assert(render() == ZOIB_OK && display_top(&screen.menu) == 3);
    for (unsigned x = 0; x < 64; ++x) assert(cell(x, 2) == 9); /* title rule */
    assert(!cell(0, 4) && (cell(0, 7) & 2)); /* chevron at y=29 */
    char before[BRAILLE_BYTES];
    memcpy(before, frame, sizeof before);
    menu_block(8);
    assert(render() == ZOIB_OK && !memcmp(frame, before, sizeof before));
    select_row(0);
    assert(render() == ZOIB_OK && (cell(0, 4) & 1) && !cell(0, 7));
    select_row(4);
    assert(render() == ZOIB_OK && !memcmp(frame, before, sizeof before));
    capture((const uint8_t[]){0x2c, 6, 4, 0, 'a', ':', 'b', 0}, 8);
    capture((const uint8_t[]){0x2e, 1, 1}, 3);
    assert(render() == ZOIB_OK && cell(63, 8) == 255);
    capture((const uint8_t[18]){0x17, 16, 'Q'}, 18);
    assert(render() == ZOIB_ESTALE);
    capture((const uint8_t[19]){0x18, 17, 'A', [18] = 1}, 19);
    assert(render() == ZOIB_OK && screen.kind == SCREEN_EDIT);
    assert(!strcmp(screen.edit.prompt, "Q") && !strcmp(screen.edit.value, "A"));
    dispatch(1, 38);
    assert(render() == ZOIB_OK && strlen(screen.grid.name) == 16 && strlen(screen.grid.title) == 16);
    dispatch(7, 112);
    assert(render() == ZOIB_OK && strlen(screen.cable.from) == 32);
    dispatch(0x0f, 255);
    assert(render() == ZOIB_OK && screen.message[255] == 0);
    capture((const uint8_t[54]){0x13, 52, 'V', [50] = 3, [51] = 255}, 54);
    assert(render() == ZOIB_OK && cell(63, 11) == 11); /* triangle: dots 1, 2 and 4 */
    dispatch(0x15, 33);
    assert(render() == ZOIB_OK && screen.kind == SCREEN_SCOPE && !cell(32, 12));
    dispatch(0x77, 9);
    assert(render() == ZOIB_ENOTSUP);
}

int main(void)
{
    struct zoib_panel_state state;
    assert(zoib_panel_snapshot((void *)&state, &state) == ZOIB_OK && requests == 3);
    assert(state.mode == 1 && state.leds[0].code == 7 && state.handlers[0] == 42);
    struct display_cursor c = {0};
    struct display_batch b;
    /* The picture requires SCREEN. The editor probes once, and must not
     * mistake an identically numbered local failure for an old PANEL. */
    for (fault = ABSENT; fault <= LOCAL_ERROR; ++fault) {
        struct display_watch w = { .session = (void *)&state };
        assert(render() == (fault == ABSENT ? ZOIB_ENOSERVICE :
                            fault == LEGACY ? ZOIB_ENOTSUP : ZOIB_EINVAL));
        unsigned before = requests;
        assert(display_poll(&w) == (fault == LOCAL_ERROR ? ZOIB_EINVAL : ZOIB_OK));
        assert(!w.session && !w.cursor.active);
        assert(display_poll(&w) == ZOIB_OK && requests == before + 1);
    }
    fault = NORMAL;

    first = base = end = UINT32_MAX - 21;
    fw_i2c_active = (struct fw_i2c_transfer){ .direction = 2, .address = 0x5e, .data = fw_display_packet };
    dispatch(99, 12);
    fw_i2c_active.address = 0x5f;
    fw_i2c_active.data = fw_led_txbuf;
    dispatch(99, 12);
    fw_i2c_active.data = fw_display_packet;
    assert(first == end);
    expect(&c, 1, "");
    dispatch(0x01, 38);
    ++fw_display_packet[36]; /* Only the meter changed. */
    panel_i2c_start();
    dispatch(0x15, 33);
    dispatch(0x15, 33);
    for (unsigned i = 0; i < 10000; ++i) {
        dispatch(0x02, 2);
        dispatch(0x16, 4);
    }
    expect(&c, 0, "\x01\x15");
    struct display_cursor late = {0};
    expect(&late, 0, "\x15");
    expect(&c, 0, "");

    /* Split a header across pages. Commands arriving between pages are
     * held for the next poll, even if they fit in the final reply. */
    dispatch(0x77, 80);
    dispatch(0x77, 255);
    fault = APPEND;
    expect(&c, 0, "\x77\x77");
    expect(&c, 0, "\x01");
    for (unsigned i = 0; i < 2; ++i) dispatch(0x11, 32);
    for (unsigned i = 0; i < 2; ++i) dispatch(0x19, 52);
    for (unsigned i = 0; i < 2; ++i) dispatch(0x1a, 1);
    expect(&c, 0, "\x11\x11\x19\x19\x1a\x1a");

    dispatch(0x07, 112);
    uint32_t previous = c.next;
    fault = OVERRUN;
    assert(display_read(NULL, &c, &b) == ZOIB_EBUSY && c.next == previous && !b.size);
    expect(&c, 1, "\x15");
    dispatch(0x01, 38);
    previous = c.next;
    fault = CORRUPT;
    assert(display_read(NULL, &c, &b) == ZOIB_EBADMSG && c.next == previous && !b.size);
    expect(&c, 0, "\x01");
    fw_i2c_active.bytes = 1;
    panel_i2c_start();
    expect(&c, 1, "");

    c = (struct display_cursor){0};
    capture((const uint8_t[28]){0x2b, 26, 2, 0, 'A'}, 28);
    capture((const uint8_t[]){0x2c, 6, 0, 0, 'a', '\n', 'b', 0}, 8);
    capture((const uint8_t[]){0x2d, 2, 0, 0}, 4);
    capture((const uint8_t[]){0x2d, 2, 1, 0}, 4);
    assert(display_read(NULL, &c, &b) == ZOIB_OK && b.kind == DISPLAY_SNAPSHOT);
    display_print(&screen, &b);
    assert(screen.kind == SCREEN_LIST && screen.menu.selected && screen.menu.cursor == 1);
    assert(!strcmp(display_label(&screen.menu, 1), "b"));
    capture((const uint8_t[35]){0x15, 33, 'L', [18] = 'R', [34] = 1}, 35);
    assert(display_read(NULL, &c, &b) == ZOIB_OK && b.kind == DISPLAY_CHANGES);
    display_print(&screen, &b);
    assert(screen.kind == SCREEN_SCOPE);
    scroll();
    braille();
    return 0;
}
