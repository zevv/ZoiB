/* Native loopback: stock dispatch -> PANEL -> SDK -> CLI.
 * cc -std=c11 -DZOIB_HOST -Isrc/shared -Isrc/firmware/include \
 *    -Isrc/host/libzoib -Isrc/host/libzoib/include test/display.c \
 *    src/host/libzoib/{panel,display,render}.c src/host/zoib/{display,render}.c \
 *    -o /tmp/display-test && /tmp/display-test
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include "internal.h"
#include "../src/host/libzoib/display.h"
#include "../src/host/zoib/display.h"
#include "../src/host/zoib/stream.h"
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

static zoib_display *observer(void)
{
    zoib_display *d;
    assert(zoib_display_create((void *)&requests, &d) == ZOIB_OK);
    return d;
}

static FILE *redirect(int *saved)
{
    FILE *f = tmpfile();
    *saved = dup(STDOUT_FILENO);
    assert(f && *saved >= 0 && !fflush(stdout) && dup2(fileno(f), STDOUT_FILENO) >= 0);
    return f;
}

static void restore(FILE *f, int saved)
{
    assert(!fflush(stdout) && dup2(saved, STDOUT_FILENO) >= 0);
    close(saved);
    rewind(f);
}

static void scroll(void)
{
    struct display_watch w = { .display = observer() };
    int saved;
    FILE *f = redirect(&saved);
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
    assert(display_poll(&w) == ZOIB_OK); /* Idle poll prints nothing. */
    restore(f, saved);
    static const char expected[] =
        "display title \"L\" item \"c\" selected \"d\" item \"e\" item \"f\"\n"
        "display title \"L\" item \"e\" selected \"f\" item \"g\" item \"h\"\n"
        "display title \"L\" item \"q\" item \"r\" item \"s\" selected \"t\"\n"
        "display unsynced\n"
        "display title \"L\" item \"a\" selected \"b\" item \"c\" item \"d\"\n"
        "display unsynced\n"
        "display title \"M\" item \"d\" selected \"e\" item \"f\" item \"g\"\n";
    char actual[sizeof expected];
    assert(fread(actual, 1, sizeof actual, f) == sizeof expected - 1);
    assert(!memcmp(expected, actual, sizeof expected - 1));
    fclose(f);

    dispatch(0x07, 112);
    fault = OVERRUN;
    assert(display_poll(&w) == ZOIB_OK && w.display && w.active);
    fault = CORRUPT;
    assert(display_poll(&w) == ZOIB_EBADMSG && !w.display);
    unsigned before = requests;
    assert(display_poll(&w) == ZOIB_OK && requests == before);
}

zoib_result monotonic_ms(void *ctx, uint64_t *out)
{
    (void)ctx;
    static uint64_t now;
    *out = now;
    now += 10;
    return ZOIB_OK;
}

zoib_result delay_ms(void *ctx, unsigned ms)
{
    (void)ctx;
    static unsigned tick;
    assert(ms == 90);
    switch (++tick) {
    case 1: break; /* Unchanged. */
    case 2: dispatch(0x77, 9); break; /* Unsupported. */
    case 3: dispatch(0x17, 16); break; /* Incomplete. */
    case 4: dispatch(0x13, 52); break; /* Full redraw. */
    case 5: fault = ABSENT; break;
    default: assert(0);
    }
    return ZOIB_OK;
}

static void formats(void)
{
    const struct display_format *snapshot = display_format("braille"), *video = display_format("y4m");
    assert(snapshot && video && !display_format("bogus"));
    zoib_display *d = observer();
    int saved;
    FILE *f = redirect(&saved);
    fault = ABSENT;
    assert(display_render(d, video) == ZOIB_ENOSERVICE);
    fault = NORMAL;
    dispatch(0x17, 16);
    assert(display_render(d, snapshot) == ZOIB_ESTALE);
    dispatch(0x13, 52);
    unsigned before = requests;
    assert(display_render(d, snapshot) == ZOIB_OK && requests == before + 1);
    assert(display_render(d, video) == ZOIB_ENOSERVICE);
    restore(f, saved);
    struct zoib_frame expected;
    assert(zoib_display_frame(d, &expected) == ZOIB_OK && expected.pixels[48][0]);
    zoib_display_destroy(d);
    char actual[BRAILLE_BYTES], text[BRAILLE_BYTES];
    display_braille(&expected, text);
    assert(fread(actual, 1, sizeof actual, f) == sizeof actual && !memcmp(actual, text, sizeof text));
    char line[128];
    assert(fgets(line, sizeof line, f) &&
           !strcmp(line, "YUV4MPEG2 W128 H64 F10:1 Ip A1:1 Cmono XCOLORRANGE=FULL\n"));
    for (unsigned i = 0; i < 5; ++i) {
        assert(fgets(line, sizeof line, f) && !strcmp(line, "FRAME\n"));
        for (unsigned y = 0; y < 64; ++y)
            for (unsigned x = 0; x < 128; ++x)
                assert(fgetc(f) == (i == 2 || i == 3 ? 0 : 255 * expected.pixels[y][x]));
    }
    assert(fgetc(f) == EOF && feof(f));
    fclose(f);
}

static char frame[BRAILLE_BYTES];
static struct {
    enum zoib_text_role role;
    char text[256];
} items[5];
static unsigned count;

static zoib_result collect(void *ctx, const struct zoib_text *item)
{
    assert(count < 5 && strlen(item->text) < sizeof items[0].text);
    items[count].role = item->role;
    strcpy(items[count++].text, item->text);
    return ctx ? ZOIB_EBUSY : ZOIB_OK;
}

/* Fresh attachment, through the same bounded history as `panel`. */
static zoib_result render(void)
{
    zoib_display *d = observer();
    int changed;
    zoib_result rc = zoib_display_poll(d, &changed);
    if (rc != ZOIB_OK) {
        zoib_display_destroy(d);
        return rc;
    }
    assert(changed);
    unsigned before = requests;
    struct zoib_frame pixels;
    count = 0;
    rc = zoib_display_frame(d, &pixels);
    assert(zoib_display_text(d, collect, NULL) == rc && requests == before);
    zoib_display_destroy(d);
    if (rc != ZOIB_OK) {
        assert(!count);
        return rc;
    }
    for (unsigned y = 0; y < 64; ++y)
        for (unsigned x = 0; x < 128; ++x) assert(pixels.pixels[y][x] <= 1);
    display_braille(&pixels, frame);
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
    dispatch(0, 0);
    assert(render() == ZOIB_OK && !count);
    for (unsigned i = 0; i < 16 * 64; ++i) assert(!cell(i % 64, i / 64));
    capture((const uint8_t[28]){0x2b, 26, 12, 0, 'M'}, 28);
    menu_block(0);
    select_row(4);
    assert(render() == ZOIB_ESTALE); /* No fabricated labels. */
    menu_block(4);
    assert(render() == ZOIB_OK && count == 5 && !strcmp(items[1].text, "d"));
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
    assert(render() == ZOIB_OK && cell(63, 8) == 255 && cell(63, 9) == 255);
    capture((const uint8_t[]){0x2c, 8, 0, 0, '\n', 'x', '\n', '\n', 'y', 0}, 10);
    capture((const uint8_t[]){0x2d, 2, 255, 255}, 4);
    assert(render() == ZOIB_OK && items[1].role == ZOIB_TEXT_ROLE_SELECTED);
    assert(!strcmp(items[1].text, "x") && !strcmp(items[2].text, "y"));
    capture((const uint8_t[18]){0x17, 16, 'Q'}, 18);
    assert(render() == ZOIB_ESTALE);
    capture((const uint8_t[19]){0x18, 17, 'A', [18] = 1}, 19);
    assert(render() == ZOIB_OK && count == 2);
    assert(!strcmp(items[0].text, "Q") && !strcmp(items[1].text, "A"));
    assert(cell(32, 5) == 36 && cell(35, 5) == 36); /* underline x=64..71, y=22 */
    dispatch(1, 38);
    assert(render() == ZOIB_OK && strlen(items[1].text) == 16 && strlen(items[3].text) == 16);
    capture((const uint8_t[40]){1, 38, 8, 'A', [19] = 'B', [35] = 255, 255, 255}, 40);
    assert(render() == ZOIB_OK && count == 2);
    for (unsigned x = 0; x < 64; ++x) assert(!cell(x, 0) && !cell(x, 14));
    capture((const uint8_t[40]){1, 38, 8, 'A', [19] = 127, [35] = 3, 0, 0, 255, 255}, 40);
    assert(render() == ZOIB_OK && cell(0, 0) && count == 4 && !strcmp(items[3].text, "undos:-01"));
    dispatch(7, 112);
    assert(render() == ZOIB_OK && count == 5 && strlen(items[0].text) == 32);
    uint8_t cable[114] = {7, 112};
    memcpy(cable + 2, "audio input", 11);
    memcpy(cable + 34, "pedal input L", 13);
    memcpy(cable + 50, "audio output", 12);
    memcpy(cable + 82, "pedal output R", 14);
    capture(cable, sizeof cable);
    assert(render() == ZOIB_OK);
    memcpy(before, frame, sizeof before);
    cable[34 + 12] = 'R';
    capture(cable, sizeof cable);
    assert(render() == ZOIB_OK && memcmp(frame, before, sizeof before));
    memcpy(before, frame, sizeof before);
    cable[82 + 13] = 'L';
    capture(cable, sizeof cable);
    assert(render() == ZOIB_OK && memcmp(frame, before, sizeof before));
    dispatch(0x0f, 255);
    assert(render() == ZOIB_OK && count == 1 && items[0].role == ZOIB_TEXT_ROLE_MESSAGE);
    capture((const uint8_t[54]){0x13, 52, 'V', [50] = 3, [51] = 255}, 54);
    assert(render() == ZOIB_OK && cell(62, 11) == 71 && !cell(63, 11)); /* knob x=124 */
    assert(cell(32, 11) == 68 && cell(1, 11) == 178); /* center tick, CV ring and left tick */
    dispatch(0x15, 33);
    assert(render() == ZOIB_OK && count == 2 && !cell(32, 12));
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
        struct display_watch w = { .display = observer() };
        assert(render() == (fault == ABSENT ? ZOIB_ENOSERVICE :
                            fault == LEGACY ? ZOIB_ENOTSUP : ZOIB_EINVAL));
        unsigned before = requests;
        assert(display_poll(&w) == (fault == LOCAL_ERROR ? ZOIB_EINVAL : ZOIB_OK));
        assert(!w.display && !w.active);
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

    zoib_display *d = observer();
    struct zoib_frame pixels;
    int changed;
    assert(zoib_display_create(NULL, &d) == ZOIB_EINVAL);
    assert(zoib_display_create((void *)&requests, NULL) == ZOIB_EINVAL);
    zoib_display_destroy(NULL);
    assert(zoib_display_poll(d, NULL) == ZOIB_EINVAL);
    assert(zoib_display_frame(d, NULL) == ZOIB_EINVAL);
    assert(zoib_display_text(d, NULL, NULL) == ZOIB_EINVAL);
    assert(zoib_display_frame(d, &pixels) == ZOIB_ESTALE);
    assert(zoib_display_poll(d, &changed) == ZOIB_OK && changed);
    assert(zoib_display_text(d, collect, NULL) == ZOIB_ESTALE);
    capture((const uint8_t[54]){0x13, 52, 'V', [18] = 'L', [34] = '9'}, 54);
    assert(zoib_display_poll(d, &changed) == ZOIB_OK && changed);
    assert(zoib_display_text(d, collect, d) == ZOIB_EBUSY && count == 1);
    count = 0;
    assert(zoib_display_text(d, collect, NULL) == ZOIB_OK && count == 3);
    assert(items[0].role == ZOIB_TEXT_ROLE_TITLE && !strcmp(items[0].text, "V"));
    assert(items[1].role == ZOIB_TEXT_ROLE_LABEL && !strcmp(items[1].text, "L"));
    assert(items[2].role == ZOIB_TEXT_ROLE_VALUE && !strcmp(items[2].text, "9"));
    assert(zoib_display_poll(d, &changed) == ZOIB_OK && !changed);
    assert(zoib_display_frame(d, &pixels) == ZOIB_OK);
    struct zoib_frame copy;
    dispatch(7, 112);
    fault = CORRUPT;
    assert(zoib_display_poll(d, &changed) == ZOIB_EBADMSG);
    assert(zoib_display_frame(d, &copy) == ZOIB_OK && !memcmp(&pixels, &copy, sizeof copy));
    assert(zoib_display_poll(d, &changed) == ZOIB_OK && changed);
    assert(zoib_display_frame(d, &copy) == ZOIB_OK && memcmp(&pixels, &copy, sizeof copy));
    /* Loss of the base invalidates both projections until a full redraw. */
    for (unsigned i = 0; i < 100; ++i) dispatch(0x19, 52);
    assert(zoib_display_poll(d, &changed) == ZOIB_OK && changed);
    assert(zoib_display_frame(d, &pixels) == ZOIB_ESTALE);
    assert(zoib_display_text(d, collect, NULL) == ZOIB_ESTALE);
    dispatch(0x18, 17);
    assert(zoib_display_poll(d, &changed) == ZOIB_OK && !changed);
    assert(zoib_display_frame(d, &pixels) == ZOIB_ESTALE);
    dispatch(0x15, 33);
    assert(zoib_display_poll(d, &changed) == ZOIB_OK && changed);
    assert(zoib_display_frame(d, &pixels) == ZOIB_OK);
    struct display_watch w = { .display = d, .active = 1 };
    fault = ABSENT;
    assert(display_poll(&w) == ZOIB_ENOSERVICE && !w.display);
    fault = NORMAL;
    scroll();
    braille();
    formats();
    return 0;
}
