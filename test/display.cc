/* The screen path in one process: stock display transfers, the PANEL
 * service (panel.cc), the SDK display (libzoib) and the CLI watch and
 * formats (zoib). Requests skip the wire: request_with_origin below calls
 * the service directly and injects faults. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <unistd.h>
#include "internal.h"
#include "../src/host/libzoib/display.h"
#include "../src/host/zoib/display.h"
#include "../src/host/zoib/stream.h"
#include "test.h"
#include "../src/firmware/packages/service/panel/panel.cc"
#include "stock/panel.h"

static unsigned requests;
enum class Fault { Normal, Append, Overrun, Corrupt, Absent, Legacy, LocalError };
static Fault fault;

/* The session calls of libzoib that the display uses. */
zoib_result zoib_status(zoib_session *s, struct zoib_status *out)
{
    (void)s;
    *out = {};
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
    if (fault == Fault::Absent || fault == Fault::Legacy || fault == Fault::LocalError) {
        *refused = fault != Fault::LocalError;
        return fault == Fault::Absent ? ZOIB_ENOSERVICE : ZOIB_EINVAL;
    }
    p[0] = version;
    p[1] = op;
    if (size) memcpy(p + 2, args, size);
    r->data = p;
    zoib_result rc = panel_request(p, size + 2, &r->size);
    if (refused) *refused = rc != ZOIB_OK;
    if (fault == Fault::Append) dispatch(0x01, 38);
    if (fault == Fault::Overrun) {
        for (unsigned i = 0; i < 100; ++i) dispatch(0x19, 52);
        dispatch(0x15, 33);
    }
    if (fault == Fault::Corrupt) p[ZPANEL_PAGE_HEADER + 1] = 255;
    fault = Fault::Normal;
    return rc;
}

static uint64_t clock_now;
static unsigned delay_tick;

zoib_result monotonic_ms(void *ctx, uint64_t *out)
{
    (void)ctx;
    *out = clock_now;
    clock_now += 10;
    return ZOIB_OK;
}

zoib_result delay_ms(void *ctx, unsigned ms)
{
    (void)ctx;
    assert(ms == 90);
    switch (++delay_tick) {
    case 1: break; /* Unchanged. */
    case 2: dispatch(0x77, 9); break; /* Unsupported. */
    case 3: dispatch(0x17, 16); break; /* Incomplete. */
    case 4: dispatch(0x13, 52); break; /* Full redraw. */
    case 5: fault = Fault::Absent; break;
    default: assert(0);
    }
    return ZOIB_OK;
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

/* Fixture: a fresh boot of the service and the observers of one test. */
static struct display_cursor c;
static zoib_display *d;
static struct display_watch w;
static int saved_stdout = -1;
static FILE *captured;
static char out[64 * 1024];
static size_t out_size;

static void setup(void *udata)
{
    (void)udata;
    for (unsigned i = 0; i < ZPANEL_HISTORY; ++i) history[i] = 0;
    first = 0; base = 0; end = 0;
    last = 0;
    stock_panel_reset();
    requests = 0;
    fault = Fault::Normal;
    clock_now = 0;
    delay_tick = 0;
    memset(frame, 0, sizeof frame);
    memset(items, 0, sizeof items);
    count = 0;
    c = {};
    d = nullptr;
    w = {};
}

static void teardown(void *udata)
{
    (void)udata;
    if (saved_stdout >= 0) {
        fflush(stdout);
        dup2(saved_stdout, STDOUT_FILENO);
        close(saved_stdout);
        saved_stdout = -1;
    }
    if (captured) fclose(captured);
    captured = nullptr;
    zoib_display_destroy(d);
    zoib_display_destroy(w.display);
}

static enum greatest_test_res observer(zoib_display **out)
{
    ASSERT_RC(ZOIB_OK, zoib_display_create((zoib_session *)&requests, out));
    PASS();
}

static enum greatest_test_res redirect(void)
{
    captured = tmpfile();
    ASSERT(captured);
    saved_stdout = dup(STDOUT_FILENO);
    ASSERT(saved_stdout >= 0);
    ASSERT_FALSE(fflush(stdout));
    ASSERT(dup2(fileno(captured), STDOUT_FILENO) >= 0);
    PASS();
}

/* Restore stdout and read what was printed into out. */
static enum greatest_test_res restore(void)
{
    ASSERT_FALSE(fflush(stdout));
    ASSERT(dup2(saved_stdout, STDOUT_FILENO) >= 0);
    close(saved_stdout);
    saved_stdout = -1;
    rewind(captured);
    out_size = fread(out, 1, sizeof out - 1, captured);
    out[out_size] = 0;
    ASSERT(feof(captured));
    fclose(captured);
    captured = nullptr;
    PASS();
}

static enum greatest_test_res expect(struct display_cursor *cursor, int gap, const char *commands)
{
    static struct display_batch b;
    ASSERT_RC(ZOIB_OK, display_read(nullptr, cursor, &b));
    ASSERT_EQ_FMT(gap, b.kind == BatchKind::Gap, "%d");
    for (unsigned i = 0; i < b.size; i += 2u + b.bytes[i + 1]) {
        unsigned want = (uint8_t)*commands;
        ASSERT(want);
        ++commands;
        ASSERT_EQ_FMT(want, (unsigned)b.bytes[i], "0x%02x");
        for (unsigned j = 0; j < b.bytes[i + 1]; ++j)
            ASSERT_EQ_FMT((unsigned)(uint8_t)(b.bytes[i] + j), (unsigned)b.bytes[i + 2 + j], "%u");
    }
    ASSERT_FALSE(*commands);
    PASS();
}

static void menu_block(unsigned top)
{
    uint8_t p[] = {0x2c, 10, (uint8_t)top, 0, 'a', '\n', 'b', '\n', 'c', '\n', 'd', 0};
    for (unsigned i = 4; i < sizeof p; i += 2) p[i] += top;
    capture(p, sizeof p);
}

static void select_row(unsigned index)
{
    const uint8_t packet[] = {0x2d, 2, (uint8_t)index, 0};
    capture(packet, sizeof packet);
}

/* Fresh attachment, through the same bounded history as `panel`. */
static enum greatest_test_res render(zoib_result want)
{
    static struct zoib_frame pixels;
    zoib_display *v;
    CHECK_CALL(observer(&v));
    int changed;
    zoib_result rc = zoib_display_poll(v, &changed);
    if (rc != ZOIB_OK) {
        zoib_display_destroy(v);
        ASSERT_RC(want, rc);
        PASS();
    }
    unsigned before = requests;
    count = 0;
    rc = zoib_display_frame(v, &pixels);
    zoib_result text = zoib_display_text(v, collect, nullptr);
    unsigned after = requests;
    zoib_display_destroy(v);
    ASSERT(changed);
    ASSERT_RC(rc, text);
    ASSERT_EQ_FMT(before, after, "%u");
    ASSERT_RC(want, rc);
    if (rc != ZOIB_OK) {
        ASSERT_EQ_FMT(0u, count, "%u");
        PASS();
    }
    for (unsigned y = 0; y < 64; ++y)
        for (unsigned x = 0; x < 128; ++x) ASSERT_LTE(pixels.pixels[y][x], 1);
    display_braille(&pixels, frame);
    const unsigned char *p = (const unsigned char *)frame;
    for (unsigned y = 0; y < 16; ++y) {
        for (unsigned x = 0; x < 64; ++x, p += 3) {
            ASSERT_EQ_FMT(0xe2u, (unsigned)p[0], "0x%02x");
            ASSERT_EQ_FMT(0xa0u, p[1] & 0xfcu, "0x%02x");
            ASSERT_EQ_FMT(0x80u, p[2] & 0xc0u, "0x%02x");
        }
        ASSERT_EQ_FMT('\n', *p++, "%d");
    }
    ASSERT_EQ(p, (const unsigned char *)frame + sizeof frame);
    PASS();
}

static unsigned cell(unsigned x, unsigned y)
{
    const unsigned char *p = (const unsigned char *)frame + BRAILLE_STRIDE * y + 3 * x;
    return ((p[1] & 3) << 6) | (p[2] & 63);
}

/* PANEL views */

TEST snapshot_reads_led_and_handler_views(void)
{
    struct zoib_panel_state state;
    ASSERT_RC(ZOIB_OK, zoib_panel_snapshot((zoib_session *)&state, &state));
    ASSERT_EQ_FMT(3u, requests, "%u");
    ASSERT_EQ_FMT(1, (int)state.mode, "%d");
    ASSERT_EQ_FMT(7, (int)state.leds[0].code, "%d");
    ASSERT_EQ_FMT(42, (int)state.handlers[0], "%d");
    PASS();
}

/* The picture requires SCREEN. The editor probes once, and must not
 * mistake an identically numbered local failure for an old PANEL. */
static const char *const fault_names[] = {
    nullptr, nullptr, nullptr, nullptr, "absent", "legacy", "local_error"
};

static zoib_result missing_screen(Fault f)
{
    return f == Fault::Absent ? ZOIB_ENOSERVICE : f == Fault::Legacy ? ZOIB_ENOTSUP : ZOIB_EINVAL;
}

TEST render_reports_missing_screen(Fault f)
{
    fault = f;
    CHECK_CALL(render(missing_screen(f)));
    PASS();
}

TEST watch_drops_display_without_screen(Fault f)
{
    fault = f;
    CHECK_CALL(observer(&w.display));
    CHECK_CALL(render(missing_screen(f)));
    ASSERT_RC(f == Fault::LocalError ? ZOIB_EINVAL : ZOIB_OK, display_poll(&w));
    ASSERT_EQ(nullptr, w.display);
    ASSERT_EQ_FMT(0, w.active, "%d");
    PASS();
}

TEST watch_probes_screen_once(Fault f)
{
    fault = f;
    CHECK_CALL(observer(&w.display));
    CHECK_CALL(render(missing_screen(f)));
    unsigned before = requests;
    (void)display_poll(&w);
    ASSERT_RC(ZOIB_OK, display_poll(&w));
    ASSERT_EQ_FMT(before + 1, requests, "%u");
    PASS();
}

/* Two histories: the capture near the 32-bit wrap, and one SDK display
 * from a fresh boot. Each stage names the input it ends with. A stage
 * first repeats the read that the tests of the stage before it check, so
 * replay(s) leaves the state that the tests of stage s start from. */
enum class DisplayStage {
    Wrapped,            /* other transfers only */
    Coalesced,          /* meter change, repeated redraws, relative churn */
    LateRead,          /* a late reader has read from the base */
    PagesSplit,        /* a header across pages, commands between pages */
    RepeatsSent,       /* relative commands, each twice */
    OverrunSent,       /* the next read overruns */
    CorruptSent,       /* the next read has a corrupt page */
    MalformedSent,     /* a malformed transfer */
    Attached,           /* fresh boot: the SDK display exists, not yet polled */
    GapSeen,           /* first poll saw the gap */
    SliderSent,        /* full slider redraw */
    SliderSeen,        /* polled */
    SliderFramed,      /* text listed, idle poll, frame read into pixels */
    CableCorruptSent, /* cable screen, the next read has a corrupt page */
    CableSeen,         /* failed poll, then a poll that drew the cable into copy */
    BaseLostSent,     /* enough commands to lose the base */
    BaseLost,          /* polled */
    PartialSent,       /* partial redraw */
    FullSent,          /* full redraw after the partial one */
};

static struct zoib_frame pixels, copy;

static enum greatest_test_res run_stage(DisplayStage s)
{
    static struct display_batch b;
    struct display_cursor late = {};
    int changed;

    switch (s) {
    case DisplayStage::Wrapped:
        first = UINT32_MAX - 21; base = first; end = first;
        fw_i2c_active.address = 0x5e;
        dispatch(99, 12);
        fw_i2c_active.address = 0x5f;
        fw_i2c_active.data = fw_led_txbuf;
        dispatch(99, 12);
        fw_i2c_active.data = fw_display_packet;
        break;
    case DisplayStage::Coalesced:
        CHECK_CALL(expect(&c, 1, ""));
        dispatch(0x01, 38);
        fw_display_packet[36] = fw_display_packet[36] + 1; /* Only the meter changed. */
        panel_i2c_start();
        dispatch(0x15, 33);
        dispatch(0x15, 33);
        for (unsigned i = 0; i < 10000; ++i) {
            dispatch(0x02, 2);
            dispatch(0x16, 4);
        }
        break;
    case DisplayStage::LateRead:
        CHECK_CALL(expect(&c, 0, "\x01\x15"));
        CHECK_CALL(expect(&late, 0, "\x15"));
        break;
    case DisplayStage::PagesSplit:
        /* Commands arriving between pages are held for the next read, even
         * if they fit in the final reply. */
        CHECK_CALL(expect(&c, 0, ""));
        dispatch(0x77, 80);
        dispatch(0x77, 255);
        fault = Fault::Append;
        break;
    case DisplayStage::RepeatsSent:
        CHECK_CALL(expect(&c, 0, "\x77\x77"));
        CHECK_CALL(expect(&c, 0, "\x01"));
        for (unsigned i = 0; i < 2; ++i) dispatch(0x11, 32);
        for (unsigned i = 0; i < 2; ++i) dispatch(0x19, 52);
        for (unsigned i = 0; i < 2; ++i) dispatch(0x1a, 1);
        break;
    case DisplayStage::OverrunSent:
        CHECK_CALL(expect(&c, 0, "\x11\x11\x19\x19\x1a\x1a"));
        dispatch(0x07, 112);
        fault = Fault::Overrun;
        break;
    case DisplayStage::CorruptSent:
        ASSERT_RC(ZOIB_EBUSY, display_read(nullptr, &c, &b));
        CHECK_CALL(expect(&c, 1, "\x15"));
        dispatch(0x01, 38);
        fault = Fault::Corrupt;
        break;
    case DisplayStage::MalformedSent:
        ASSERT_RC(ZOIB_EBADMSG, display_read(nullptr, &c, &b));
        CHECK_CALL(expect(&c, 0, "\x01"));
        fw_i2c_active.bytes = 1;
        panel_i2c_start();
        break;
    case DisplayStage::Attached:
        CHECK_CALL(observer(&d));
        break;
    case DisplayStage::GapSeen:
        ASSERT_RC(ZOIB_ESTALE, zoib_display_frame(d, &pixels));
        ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
        ASSERT(changed);
        break;
    case DisplayStage::SliderSent:
        ASSERT_RC(ZOIB_ESTALE, zoib_display_text(d, collect, nullptr));
        { uint8_t p[54]{0x13, 52, 'V'}; p[18] = 'L'; p[34] = '9'; capture(p, sizeof p); }
        break;
    case DisplayStage::SliderSeen:
        ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
        ASSERT(changed);
        break;
    case DisplayStage::SliderFramed:
        ASSERT_RC(ZOIB_EBUSY, zoib_display_text(d, collect, d));
        count = 0;
        ASSERT_RC(ZOIB_OK, zoib_display_text(d, collect, nullptr));
        ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
        ASSERT_FALSE(changed);
        ASSERT_RC(ZOIB_OK, zoib_display_frame(d, &pixels));
        break;
    case DisplayStage::CableCorruptSent:
        dispatch(7, 112);
        fault = Fault::Corrupt;
        break;
    case DisplayStage::CableSeen:
        ASSERT_RC(ZOIB_EBADMSG, zoib_display_poll(d, &changed));
        ASSERT_RC(ZOIB_OK, zoib_display_frame(d, &copy));
        ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
        ASSERT(changed);
        ASSERT_RC(ZOIB_OK, zoib_display_frame(d, &copy));
        break;
    case DisplayStage::BaseLostSent:
        for (unsigned i = 0; i < 100; ++i) dispatch(0x19, 52);
        break;
    case DisplayStage::BaseLost:
        ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
        ASSERT(changed);
        break;
    case DisplayStage::PartialSent:
        ASSERT_RC(ZOIB_ESTALE, zoib_display_frame(d, &pixels));
        ASSERT_RC(ZOIB_ESTALE, zoib_display_text(d, collect, nullptr));
        dispatch(0x18, 17);
        break;
    case DisplayStage::FullSent:
        ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
        ASSERT_FALSE(changed);
        ASSERT_RC(ZOIB_ESTALE, zoib_display_frame(d, &pixels));
        dispatch(0x15, 33);
        break;
    }
    PASS();
}

/* Run every stage of the history of last, up to and including last. */
static enum greatest_test_res replay(DisplayStage last)
{
    auto first = last < DisplayStage::Attached ? DisplayStage::Wrapped : DisplayStage::Attached;
    for (int i = (int)first; i <= (int)last; ++i) CHECK_CALL(run_stage((DisplayStage)i));
    PASS();
}

/* History capture */

TEST other_transfers_are_not_captured(void)
{
    CHECK_CALL(replay(DisplayStage::Wrapped));
    ASSERT_EQ_FMT((uint32_t)end, (uint32_t)first, "%" PRIu32);
    PASS();
}

TEST empty_history_reads_as_gap(void)
{
    CHECK_CALL(replay(DisplayStage::Wrapped));
    CHECK_CALL(expect(&c, 1, ""));
    PASS();
}

TEST redraws_coalesce_and_late_reader_starts_at_base(void)
{
    struct display_cursor late = {};
    CHECK_CALL(replay(DisplayStage::Coalesced));
    CHECK_CALL(expect(&c, 0, "\x01\x15"));
    CHECK_CALL(expect(&late, 0, "\x15"));
    PASS();
}

TEST caught_up_reader_reads_nothing(void)
{
    CHECK_CALL(replay(DisplayStage::LateRead));
    CHECK_CALL(expect(&c, 0, ""));
    PASS();
}

/* A header split across pages, and commands between the pages. */
TEST commands_between_pages_wait_for_next_read(void)
{
    CHECK_CALL(replay(DisplayStage::PagesSplit));
    CHECK_CALL(expect(&c, 0, "\x77\x77"));
    CHECK_CALL(expect(&c, 0, "\x01"));
    PASS();
}

TEST relative_commands_reach_reader_twice(void)
{
    CHECK_CALL(replay(DisplayStage::RepeatsSent));
    CHECK_CALL(expect(&c, 0, "\x11\x11\x19\x19\x1a\x1a"));
    PASS();
}

TEST overrun_keeps_cursor_then_reads_gap_from_base(void)
{
    static struct display_batch b;
    CHECK_CALL(replay(DisplayStage::OverrunSent));
    uint32_t previous = c.next;
    ASSERT_RC(ZOIB_EBUSY, display_read(nullptr, &c, &b));
    ASSERT_EQ_FMT(previous, c.next, "%" PRIu32);
    ASSERT_EQ_FMT(0u, b.size, "%u");
    CHECK_CALL(expect(&c, 1, "\x15"));
    PASS();
}

TEST corrupt_page_keeps_cursor_then_resumes(void)
{
    static struct display_batch b;
    CHECK_CALL(replay(DisplayStage::CorruptSent));
    uint32_t previous = c.next;
    ASSERT_RC(ZOIB_EBADMSG, display_read(nullptr, &c, &b));
    ASSERT_EQ_FMT(previous, c.next, "%" PRIu32);
    ASSERT_EQ_FMT(0u, b.size, "%u");
    CHECK_CALL(expect(&c, 0, "\x01"));
    PASS();
}

TEST malformed_transfer_forces_gap(void)
{
    CHECK_CALL(replay(DisplayStage::MalformedSent));
    CHECK_CALL(expect(&c, 1, ""));
    PASS();
}

/* SDK display from a fresh boot */

TEST create_rejects_null_arguments(void)
{
    CHECK_CALL(replay(DisplayStage::Attached));
    zoib_display *other = d;
    ASSERT_RC(ZOIB_EINVAL, zoib_display_create(nullptr, &other));
    ASSERT_RC(ZOIB_EINVAL, zoib_display_create((zoib_session *)&requests, nullptr));
    zoib_display_destroy(nullptr);
    PASS();
}

TEST calls_reject_null_arguments(void)
{
    CHECK_CALL(replay(DisplayStage::Attached));
    ASSERT_RC(ZOIB_EINVAL, zoib_display_poll(d, nullptr));
    ASSERT_RC(ZOIB_EINVAL, zoib_display_frame(d, nullptr));
    ASSERT_RC(ZOIB_EINVAL, zoib_display_text(d, nullptr, nullptr));
    PASS();
}

TEST first_poll_after_stale_frame_reports_change(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::Attached));
    ASSERT_RC(ZOIB_ESTALE, zoib_display_frame(d, &pixels));
    ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
    ASSERT(changed);
    PASS();
}

TEST text_after_gap_is_stale(void)
{
    CHECK_CALL(replay(DisplayStage::GapSeen));
    ASSERT_RC(ZOIB_ESTALE, zoib_display_text(d, collect, nullptr));
    PASS();
}

TEST full_redraw_reports_change(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::SliderSent));
    ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
    ASSERT(changed);
    PASS();
}

TEST text_lists_slider_roles(void)
{
    CHECK_CALL(replay(DisplayStage::SliderSeen));
    ASSERT_RC(ZOIB_EBUSY, zoib_display_text(d, collect, d));
    ASSERT_EQ_FMT(1u, count, "%u"); /* a visitor error stops the listing */
    count = 0;
    ASSERT_RC(ZOIB_OK, zoib_display_text(d, collect, nullptr));
    ASSERT_EQ_FMT(3u, count, "%u");
    ASSERT_EQ_FMT(ZOIB_TEXT_ROLE_TITLE, items[0].role, "%d");
    ASSERT_STR_EQ("V", items[0].text);
    ASSERT_EQ_FMT(ZOIB_TEXT_ROLE_LABEL, items[1].role, "%d");
    ASSERT_STR_EQ("L", items[1].text);
    ASSERT_EQ_FMT(ZOIB_TEXT_ROLE_VALUE, items[2].role, "%d");
    ASSERT_STR_EQ("9", items[2].text);
    PASS();
}

TEST idle_poll_reports_no_change(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::SliderSeen));
    ASSERT_RC(ZOIB_EBUSY, zoib_display_text(d, collect, d));
    count = 0;
    ASSERT_RC(ZOIB_OK, zoib_display_text(d, collect, nullptr));
    ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
    ASSERT_FALSE(changed);
    PASS();
}

TEST corrupt_page_fails_poll_and_keeps_frame(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::CableCorruptSent));
    ASSERT_RC(ZOIB_EBADMSG, zoib_display_poll(d, &changed));
    ASSERT_RC(ZOIB_OK, zoib_display_frame(d, &copy));
    ASSERT_MEM_EQ(&pixels, &copy, sizeof copy);
    PASS();
}

TEST poll_after_corrupt_page_shows_new_screen(void)
{
    CHECK_CALL(replay(DisplayStage::CableSeen));
    ASSERT_FALSE(!memcmp(&pixels, &copy, sizeof copy));
    PASS();
}

TEST base_loss_reports_change_and_invalidates_frame_and_text(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::BaseLostSent));
    ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
    ASSERT(changed);
    ASSERT_RC(ZOIB_ESTALE, zoib_display_frame(d, &pixels));
    ASSERT_RC(ZOIB_ESTALE, zoib_display_text(d, collect, nullptr));
    PASS();
}

TEST partial_redraw_keeps_frame_stale(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::PartialSent));
    ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
    ASSERT_FALSE(changed);
    ASSERT_RC(ZOIB_ESTALE, zoib_display_frame(d, &pixels));
    PASS();
}

TEST full_redraw_restores_frame(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::FullSent));
    ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
    ASSERT(changed);
    ASSERT_RC(ZOIB_OK, zoib_display_frame(d, &pixels));
    PASS();
}

TEST active_watch_reports_lost_service(void)
{
    int changed;
    CHECK_CALL(replay(DisplayStage::FullSent));
    ASSERT_RC(ZOIB_OK, zoib_display_poll(d, &changed));
    ASSERT_RC(ZOIB_OK, zoib_display_frame(d, &pixels));
    w = { .display = d, .active = 1 };
    d = nullptr;
    fault = Fault::Absent;
    ASSERT_RC(ZOIB_ENOSERVICE, display_poll(&w));
    ASSERT_EQ(nullptr, w.display);
    PASS();
}


/* `panel` watch output while a menu scrolls */

static const char *const scroll_output[] = {
    "display title \"L\" item \"c\" selected \"d\" item \"e\" item \"f\"\n",
    "",
    "display title \"L\" item \"e\" selected \"f\" item \"g\" item \"h\"\n",
    "display title \"L\" item \"q\" item \"r\" item \"s\" selected \"t\"\n",
    "display unsynced\n",
    "display title \"L\" item \"a\" selected \"b\" item \"c\" item \"d\"\n",
    "display unsynced\n",
    "display title \"M\" item \"d\" selected \"e\" item \"f\" item \"g\"\n",
    "",
};

constexpr int SCROLL_OVERRUN = 9; /* after the views: the next read overruns */

static void scroll_input(unsigned step)
{
    switch (step) {
    case 0:
        capture((const uint8_t[28]){0x2b, 26, 20, 0, 'L'}, 28);
        menu_block(0);
        menu_block(4);
        select_row(0);
        select_row(3);
        break; /* Late attach, only the settled view. */
    case 1: menu_block(8); break; /* Prefetch alone is invisible. */
    case 2: select_row(4); select_row(5); break;
    case 3:
        menu_block(12);
        menu_block(16);
        select_row(17);
        select_row(19);
        break;
    case 4: select_row(1); break; /* Row 17 has evicted row 1. Never print its label for row 1. */
    case 5: menu_block(0); break;
    case 6:
        /* The next menu opens partway down the list. Its cursor arrives in
         * the next poll: never report the prefetched first four rows. */
        capture((const uint8_t[28]){0x2b, 26, 12, 0, 'M'}, 28);
        menu_block(0);
        menu_block(4);
        break;
    case 7: select_row(4); break;
    case 8: break; /* Idle poll prints nothing. */
    case SCROLL_OVERRUN:
        dispatch(0x07, 112);
        fault = Fault::Overrun;
        break;
    }
}

/* Feed scroll steps 0..step, polling the watch after each; out holds the
 * output of the last poll. */
static enum greatest_test_res scroll_to(unsigned step)
{
    if (!w.display) CHECK_CALL(observer(&w.display));
    for (unsigned k = 0; k <= step; ++k) {
        scroll_input(k);
        CHECK_CALL(redirect());
        zoib_result rc = display_poll(&w);
        CHECK_CALL(restore());
        ASSERT_RC(ZOIB_OK, rc);
    }
    PASS();
}

TEST scroll_prints_view(unsigned step)
{
    CHECK_CALL(scroll_to(step));
    ASSERT_STR_EQ(scroll_output[step], out);
    PASS();
}

TEST watch_survives_overrun(void)
{
    CHECK_CALL(scroll_to(SCROLL_OVERRUN));
    ASSERT(w.display);
    ASSERT(w.active);
    PASS();
}

TEST watch_drops_display_on_corrupt_page(void)
{
    CHECK_CALL(scroll_to(SCROLL_OVERRUN));
    fault = Fault::Corrupt;
    ASSERT_RC(ZOIB_EBADMSG, display_poll(&w));
    ASSERT_EQ(nullptr, w.display);
    PASS();
}

TEST dropped_watch_makes_no_requests(void)
{
    CHECK_CALL(scroll_to(SCROLL_OVERRUN));
    fault = Fault::Corrupt;
    ASSERT_RC(ZOIB_EBADMSG, display_poll(&w));
    unsigned before = requests;
    ASSERT_RC(ZOIB_OK, display_poll(&w));
    ASSERT_EQ_FMT(before, requests, "%u");
    PASS();
}

/* Braille snapshots of each screen kind */

static uint8_t cable[114];

static void braille_input(unsigned step)
{
    switch (step) {
    case 0: dispatch(0, 0); break;
    case 1:
        capture((const uint8_t[28]){0x2b, 26, 12, 0, 'M'}, 28);
        menu_block(0);
        select_row(4);
        break;
    case 2: menu_block(4); break;
    case 3: menu_block(8); break;
    case 4: select_row(0); break;
    case 5: select_row(4); break;
    case 6:
        capture((const uint8_t[]){0x2c, 6, 4, 0, 'a', ':', 'b', 0}, 8);
        capture((const uint8_t[]){0x2e, 1, 1}, 3);
        break;
    case 7:
        capture((const uint8_t[]){0x2c, 8, 0, 0, '\n', 'x', '\n', '\n', 'y', 0}, 10);
        capture((const uint8_t[]){0x2d, 2, 255, 255}, 4);
        break;
    case 8: capture((const uint8_t[18]){0x17, 16, 'Q'}, 18); break;
    case 9: { uint8_t p[19]{0x18, 17, 'A'}; p[18] = 1; capture(p, sizeof p); } break;
    case 10: dispatch(1, 38); break;
    case 11: { uint8_t p[40]{1, 38, 8, 'A'}; p[19] = 'B'; p[35] = 255; p[36] = 255; p[37] = 255; capture(p, sizeof p); } break;
    case 12: { uint8_t p[40]{1, 38, 8, 'A'}; p[19] = 127; p[35] = 3; p[36] = 0; p[37] = 0; p[38] = 255; p[39] = 255; capture(p, sizeof p); } break;
    case 13: dispatch(7, 112); break;
    case 14:
        memset(cable, 0, sizeof cable);
        cable[0] = 7;
        cable[1] = 112;
        memcpy(cable + 2, "audio input", 11);
        memcpy(cable + 34, "pedal input L", 13);
        memcpy(cable + 50, "audio output", 12);
        memcpy(cable + 82, "pedal output R", 14);
        capture(cable, sizeof cable);
        break;
    case 15:
        cable[34 + 12] = 'R';
        capture(cable, sizeof cable);
        break;
    case 16:
        cable[82 + 13] = 'L';
        capture(cable, sizeof cable);
        break;
    case 17: dispatch(0x0f, 255); break;
    case 18: { uint8_t p[54]{0x13, 52, 'V'}; p[50] = 3; p[51] = 255; capture(p, sizeof p); } break;
    case 19: dispatch(0x15, 33); break;
    case 20: dispatch(0x77, 9); break;
    }
}

static void braille_to(unsigned step)
{
    for (unsigned k = 0; k <= step; ++k) braille_input(k);
}

static char before[BRAILLE_BYTES];

TEST blank_screen_has_no_text_or_dots(void)
{
    braille_to(0);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(0u, count, "%u");
    for (unsigned i = 0; i < 16 * 64; ++i) ASSERT_EQ_FMT(0u, cell(i % 64, i / 64), "%u");
    PASS();
}

TEST menu_without_labels_is_stale(void)
{
    braille_to(1);
    CHECK_CALL(render(ZOIB_ESTALE)); /* No fabricated labels. */
    PASS();
}

TEST menu_lists_title_and_rows(void)
{
    braille_to(2);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(5u, count, "%u");
    ASSERT_STR_EQ("d", items[1].text);
    PASS();
}

TEST menu_draws_title_rule(void)
{
    braille_to(2);
    CHECK_CALL(render(ZOIB_OK));
    for (unsigned x = 0; x < 64; ++x) ASSERT_EQ_FMT(9u, cell(x, 2), "%u"); /* title rule */
    PASS();
}

TEST menu_draws_chevron_at_cursor(void)
{
    braille_to(2);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(0u, cell(0, 4), "%u");
    ASSERT(cell(0, 7) & 2); /* chevron at y=29 */
    PASS();
}

TEST menu_prefetch_keeps_frame(void)
{
    braille_to(2);
    CHECK_CALL(render(ZOIB_OK));
    memcpy(before, frame, sizeof before);
    braille_input(3);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_MEM_EQ(before, frame, sizeof before);
    PASS();
}

TEST menu_cursor_moves_chevron(void)
{
    braille_to(4);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT(cell(0, 4) & 1);
    ASSERT_EQ_FMT(0u, cell(0, 7), "%u");
    PASS();
}

TEST menu_cursor_return_restores_frame(void)
{
    braille_to(2);
    CHECK_CALL(render(ZOIB_OK));
    memcpy(before, frame, sizeof before);
    for (unsigned k = 3; k <= 5; ++k) braille_input(k);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_MEM_EQ(before, frame, sizeof before);
    PASS();
}

TEST menu_style_one_draws_colon_rows(void)
{
    braille_to(6);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(255u, cell(63, 8), "%u");
    ASSERT_EQ_FMT(255u, cell(63, 9), "%u");
    PASS();
}

TEST menu_rows_replace_labels_and_negative_cursor_selects(void)
{
    braille_to(7);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(ZOIB_TEXT_ROLE_SELECTED, items[1].role, "%d");
    ASSERT_STR_EQ("x", items[1].text);
    ASSERT_STR_EQ("y", items[2].text);
    PASS();
}

TEST prompt_without_value_is_stale(void)
{
    braille_to(8);
    CHECK_CALL(render(ZOIB_ESTALE));
    PASS();
}

TEST edit_lists_prompt_and_value(void)
{
    braille_to(9);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(2u, count, "%u");
    ASSERT_STR_EQ("Q", items[0].text);
    ASSERT_STR_EQ("A", items[1].text);
    PASS();
}

TEST edit_underlines_cursor(void)
{
    braille_to(9);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(36u, cell(32, 5), "%u"); /* underline x=64..71, y=22 */
    ASSERT_EQ_FMT(36u, cell(35, 5), "%u");
    PASS();
}

TEST grid_names_use_16_chars(void)
{
    braille_to(10);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT((size_t)16, strlen(items[1].text), "%zu");
    ASSERT_EQ_FMT((size_t)16, strlen(items[3].text), "%zu");
    PASS();
}

TEST grid_without_page_or_footer_lists_two_items_and_blank_edges(void)
{
    braille_to(11);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(2u, count, "%u");
    for (unsigned x = 0; x < 64; ++x) {
        ASSERT_EQ_FMT(0u, cell(x, 0), "%u");
        ASSERT_EQ_FMT(0u, cell(x, 14), "%u");
    }
    PASS();
}

TEST grid_draws_page(void)
{
    braille_to(12);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT(cell(0, 0));
    PASS();
}

TEST grid_footer_shows_negative_undos(void)
{
    braille_to(12);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(4u, count, "%u");
    ASSERT_STR_EQ("undos:-01", items[3].text);
    PASS();
}

TEST cable_lists_five_items(void)
{
    braille_to(13);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(5u, count, "%u");
    ASSERT_EQ_FMT((size_t)32, strlen(items[0].text), "%zu");
    PASS();
}

TEST cable_renders_jack_names(void)
{
    braille_to(14);
    CHECK_CALL(render(ZOIB_OK));
    PASS();
}

TEST cable_input_side_changes_frame(void)
{
    braille_to(14);
    CHECK_CALL(render(ZOIB_OK));
    memcpy(before, frame, sizeof before);
    braille_input(15);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_FALSE(!memcmp(frame, before, sizeof before));
    PASS();
}

TEST cable_output_side_changes_frame(void)
{
    braille_to(15);
    CHECK_CALL(render(ZOIB_OK));
    memcpy(before, frame, sizeof before);
    braille_input(16);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_FALSE(!memcmp(frame, before, sizeof before));
    PASS();
}

TEST popup_lists_message(void)
{
    braille_to(17);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(1u, count, "%u");
    ASSERT_EQ_FMT(ZOIB_TEXT_ROLE_MESSAGE, items[0].role, "%d");
    PASS();
}

TEST slider_draws_knob_ticks_and_cv_ring(void)
{
    braille_to(18);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(71u, cell(62, 11), "%u"); /* knob x=124 */
    ASSERT_EQ_FMT(0u, cell(63, 11), "%u");
    ASSERT_EQ_FMT(68u, cell(32, 11), "%u"); /* center tick, CV ring and left tick */
    ASSERT_EQ_FMT(178u, cell(1, 11), "%u");
    PASS();
}

TEST scope_replaces_slider(void)
{
    braille_to(19);
    CHECK_CALL(render(ZOIB_OK));
    ASSERT_EQ_FMT(2u, count, "%u");
    ASSERT_EQ_FMT(0u, cell(32, 12), "%u");
    PASS();
}

TEST unknown_screen_is_unsupported(void)
{
    braille_to(20);
    CHECK_CALL(render(ZOIB_ENOTSUP));
    PASS();
}

/* CLI snapshot and video formats */

static const struct display_format *snapshot, *video;
static struct zoib_frame expected;
static zoib_result video_absent, video_end, snapshot_stale, snapshot_ok;
static unsigned snapshot_requests;

/* One render sequence; out holds the braille snapshot and then the video. */
static enum greatest_test_res formats_run(void)
{
    snapshot = display_format("braille");
    video = display_format("y4m");
    ASSERT(snapshot);
    ASSERT(video);
    CHECK_CALL(observer(&d));
    CHECK_CALL(redirect());
    fault = Fault::Absent;
    video_absent = display_render(d, video);
    fault = Fault::Normal;
    dispatch(0x17, 16);
    snapshot_stale = display_render(d, snapshot);
    dispatch(0x13, 52);
    unsigned prior = requests;
    snapshot_ok = display_render(d, snapshot);
    snapshot_requests = requests - prior;
    video_end = display_render(d, video);
    CHECK_CALL(restore());
    ASSERT_RC(ZOIB_OK, zoib_display_frame(d, &expected));
    PASS();
}

TEST format_names_resolve(void)
{
    ASSERT(display_format("braille"));
    ASSERT(display_format("y4m"));
    ASSERT_EQ(nullptr, display_format("bogus"));
    PASS();
}

TEST video_without_service_fails(void)
{
    CHECK_CALL(formats_run());
    ASSERT_RC(ZOIB_ENOSERVICE, video_absent);
    PASS();
}

TEST snapshot_of_incomplete_screen_is_stale(void)
{
    CHECK_CALL(formats_run());
    ASSERT_RC(ZOIB_ESTALE, snapshot_stale);
    PASS();
}

TEST snapshot_reads_once(void)
{
    CHECK_CALL(formats_run());
    ASSERT_RC(ZOIB_OK, snapshot_ok);
    ASSERT_EQ_FMT(1u, snapshot_requests, "%u");
    PASS();
}

TEST video_ends_when_service_goes(void)
{
    CHECK_CALL(formats_run());
    ASSERT_RC(ZOIB_ENOSERVICE, video_end);
    PASS();
}

TEST video_frame_is_drawn(void)
{
    CHECK_CALL(formats_run());
    ASSERT(expected.pixels[48][0]);
    PASS();
}

TEST snapshot_prints_braille(void)
{
    char text[BRAILLE_BYTES];
    CHECK_CALL(formats_run());
    display_braille(&expected, text);
    ASSERT(out_size >= sizeof text);
    ASSERT_MEM_EQ(text, out, sizeof text);
    PASS();
}

static const char y4m_header[] = "YUV4MPEG2 W128 H64 F10:1 Ip A1:1 Cmono XCOLORRANGE=FULL\n";

TEST video_starts_with_y4m_header(void)
{
    CHECK_CALL(formats_run());
    ASSERT(out_size >= BRAILLE_BYTES + sizeof y4m_header - 1);
    ASSERT_STRN_EQ(y4m_header, out + BRAILLE_BYTES, sizeof y4m_header - 1);
    PASS();
}

TEST video_blanks_unsupported_and_incomplete_frames(void)
{
    CHECK_CALL(formats_run());
    const char *p = out + BRAILLE_BYTES + sizeof y4m_header - 1, *limit = out + out_size;
    for (unsigned i = 0; i < 5; ++i) {
        ASSERT(limit - p >= 6);
        ASSERT_STRN_EQ("FRAME\n", p, 6);
        p += 6;
        ASSERT(limit - p >= 64 * 128);
        for (unsigned y = 0; y < 64; ++y)
            for (unsigned x = 0; x < 128; ++x, ++p)
                ASSERT_EQ_FMT(i == 2 || i == 3 ? 0 : 255 * expected.pixels[y][x], (unsigned char)*p, "%d");
    }
    ASSERT_EQ(limit, p);
    PASS();
}

SUITE(panel_views)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(snapshot_reads_led_and_handler_views);
    for (int i = (int)Fault::Absent; i <= (int)Fault::LocalError; ++i) {
        auto f = (Fault)i;
        greatest_set_test_suffix(fault_names[(int)f]);
        RUN_TESTp(render_reports_missing_screen, f);
        greatest_set_test_suffix(fault_names[(int)f]);
        RUN_TESTp(watch_drops_display_without_screen, f);
        greatest_set_test_suffix(fault_names[(int)f]);
        RUN_TESTp(watch_probes_screen_once, f);
    }
}

SUITE(capture_history)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(other_transfers_are_not_captured);
    RUN_TEST(empty_history_reads_as_gap);
    RUN_TEST(redraws_coalesce_and_late_reader_starts_at_base);
    RUN_TEST(caught_up_reader_reads_nothing);
    RUN_TEST(commands_between_pages_wait_for_next_read);
    RUN_TEST(relative_commands_reach_reader_twice);
    RUN_TEST(overrun_keeps_cursor_then_reads_gap_from_base);
    RUN_TEST(corrupt_page_keeps_cursor_then_resumes);
    RUN_TEST(malformed_transfer_forces_gap);
}

SUITE(sdk_display)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(create_rejects_null_arguments);
    RUN_TEST(calls_reject_null_arguments);
    RUN_TEST(first_poll_after_stale_frame_reports_change);
    RUN_TEST(text_after_gap_is_stale);
    RUN_TEST(full_redraw_reports_change);
    RUN_TEST(text_lists_slider_roles);
    RUN_TEST(idle_poll_reports_no_change);
    RUN_TEST(corrupt_page_fails_poll_and_keeps_frame);
    RUN_TEST(poll_after_corrupt_page_shows_new_screen);
    RUN_TEST(base_loss_reports_change_and_invalidates_frame_and_text);
    RUN_TEST(partial_redraw_keeps_frame_stale);
    RUN_TEST(full_redraw_restores_frame);
    RUN_TEST(active_watch_reports_lost_service);
}

SUITE(watch_scroll)
{
    static const char *const names[] = {
        "late_attach", "prefetch", "scroll", "far_scroll", "evicted_row",
        "refetched_rows", "menu_midway", "menu_cursor", "idle"
    };
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    for (unsigned k = 0; k < sizeof names / sizeof *names; ++k) {
        greatest_set_test_suffix(names[k]);
        RUN_TESTp(scroll_prints_view, k);
    }
    RUN_TEST(watch_survives_overrun);
    RUN_TEST(watch_drops_display_on_corrupt_page);
    RUN_TEST(dropped_watch_makes_no_requests);
}

SUITE(braille)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(blank_screen_has_no_text_or_dots);
    RUN_TEST(menu_without_labels_is_stale);
    RUN_TEST(menu_lists_title_and_rows);
    RUN_TEST(menu_draws_title_rule);
    RUN_TEST(menu_draws_chevron_at_cursor);
    RUN_TEST(menu_prefetch_keeps_frame);
    RUN_TEST(menu_cursor_moves_chevron);
    RUN_TEST(menu_cursor_return_restores_frame);
    RUN_TEST(menu_style_one_draws_colon_rows);
    RUN_TEST(menu_rows_replace_labels_and_negative_cursor_selects);
    RUN_TEST(prompt_without_value_is_stale);
    RUN_TEST(edit_lists_prompt_and_value);
    RUN_TEST(edit_underlines_cursor);
    RUN_TEST(grid_names_use_16_chars);
    RUN_TEST(grid_without_page_or_footer_lists_two_items_and_blank_edges);
    RUN_TEST(grid_draws_page);
    RUN_TEST(grid_footer_shows_negative_undos);
    RUN_TEST(cable_lists_five_items);
    RUN_TEST(cable_renders_jack_names);
    RUN_TEST(cable_input_side_changes_frame);
    RUN_TEST(cable_output_side_changes_frame);
    RUN_TEST(popup_lists_message);
    RUN_TEST(slider_draws_knob_ticks_and_cv_ring);
    RUN_TEST(scope_replaces_slider);
    RUN_TEST(unknown_screen_is_unsupported);
}

SUITE(formats)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(format_names_resolve);
    RUN_TEST(video_without_service_fails);
    RUN_TEST(snapshot_of_incomplete_screen_is_stale);
    RUN_TEST(snapshot_reads_once);
    RUN_TEST(video_ends_when_service_goes);
    RUN_TEST(video_frame_is_drawn);
    RUN_TEST(snapshot_prints_braille);
    RUN_TEST(video_starts_with_y4m_header);
    RUN_TEST(video_blanks_unsupported_and_incomplete_frames);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(panel_views);
    RUN_SUITE(capture_history);
    RUN_SUITE(sdk_display);
    RUN_SUITE(watch_scroll);
    RUN_SUITE(braille);
    RUN_SUITE(formats);
    GREATEST_MAIN_END();
}
