/* SDK to MONITOR over native Z2 loopback with a mock package inventory. */
#include <assert.h>
#include <stdlib.h>
#include "internal.h"
#include "zoia.h"
#include "zmod.h"
#include "test.h"
#include "fake/transfer.h"
#include "stock/monitor.h"
#include "stock/sd_busy.h"
#include "stock/modules.h"
#include "../src/firmware/packages/service/monitor/router.cc"
#include "../src/firmware/packages/service/monitor/zmon.cc"
#include "../src/firmware/packages/service/monitor/metrics.cc"

const zinfo_t zoib_info = {};

struct state {
    uint32_t pad, level;
};

static uint32_t counter = 7, wide = 0xfffffffe;
/* The firmware rejects metric functions at odd addresses, even on a host. */
[[gnu::aligned(2)]] static uint32_t answer(void) { return 42; }
[[gnu::aligned(2)]] static uint32_t where(zinst_t *inst) { return inst->key * 100u + inst->page; }

ZMETRIC_VAR(counter, counter);
ZMETRIC_FN(answer, answer);
ZMETRIC_VAR(abcdefgh, wide);
ZMOD_METRIC_TABLE(spec_metrics, ZMOD_METRIC_VAR(level, struct state, level), ZMOD_METRIC_FN(where, where));
ZMETRIC_VAR(p1, counter);
ZMETRIC_VAR(p2, counter);
ZMETRIC_VAR(p3, counter);
ZMETRIC_VAR(p4, counter);
constexpr int RECORDS = 9, PACKAGE_RECORDS = 7;

extern const struct zmetric __start_zmetrics[], __stop_zmetrics[];

/* Interleave modules so insertion order differs from saved patch order.
 * The others are a stock module and a module of another package. */
constexpr int OWN = 13, OTHERS = 2, INSTANCES = OWN + OTHERS;
static struct zmetric table[RECORDS], elsewhere[2];
static struct zoib_metrics test_package, empty_package;
static struct zmod spec, stock_spec, other_spec;
static zinst_t insts[INSTANCES];
static zlist_t nodes[INSTANCES];
static struct state states[INSTANCES];

static zoib_result installed(unsigned index, struct zoib_metrics *out)
{
    if (!out) return ZOIB_EINVAL;
    if (index > 1) return ZOIB_ENOENT;
    *out = index ? empty_package : test_package;
    return ZOIB_OK;
}

static const struct zoib_INSTALL_v5 install = { .metrics = installed };

static unsigned record(const char *name)
{
    for (unsigned i = 0; i < RECORDS; ++i)
        if (!strncmp(table[i].name, name, ZMETRIC_NAME_SIZE)) return i;
    assert(0);
    return 0;
}

static int ours(unsigned i) { return i % 7 != 3; }

static void patch(void)
{
    uintptr_t a = (uintptr_t)answer, w = (uintptr_t)where;
    const uint8_t *text = (const uint8_t *)(a < w ? a : w);
    test_package = {
        .active = { .name = { "TEST" }, .size = (uint32_t)(a < w ? w - a : a - w) + 2 },
        .image = text, .table = table, .text = (uint32_t)(a < w ? w - a : a - w) + 2, .count = RECORDS,
    };
    empty_package = { .active = { .name = { "EMPTY" } } };
    assert(__stop_zmetrics - __start_zmetrics == RECORDS);
    memcpy(table, __start_zmetrics, sizeof table);
    spec = { .magic = ZMOD_MAGIC, .metrics = &table[record("level")], .nmetrics = 2 };
    stock_spec = { .metrics = spec.metrics, .nmetrics = 2 };
    other_spec = { .magic = ZMOD_MAGIC, .metrics = elsewhere, .nmetrics = 2 };
    stock_modules_reset();
    for (unsigned i = 0; i < INSTANCES; ++i) {
        const struct zmod *desc = ours(i) ? &spec : i % 2 ? &stock_spec : &other_spec;
        insts[i] = (zinst_t){ .desc = &desc->vdesc,
                              .state = &states[i], .page = (uint8_t)(i * 5 % 3), .key = (uint8_t)(39 - i) };
        states[i] = { .level = 1000 + i };
        nodes[i] = (zlist_t){ .item = &insts[i], .next = i + 1 < INSTANCES ? &nodes[i + 1] : 0 };
    }
    stock_modules = nodes;
}

static unsigned module_of(unsigned i)
{
    unsigned n = 0;
    for (unsigned j = 0; j < INSTANCES; ++j)
        n += insts[j].page * 64 + insts[j].key < insts[i].page * 64 + insts[i].key;
    return n;
}

/* Loopback */

static zoib_result send_frame(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    midi_length = 0;
    for (size_t i = 0; i < n; ++i) hook_midi_rx(p[i]);
    return ZOIB_OK;
}

static zoib_result receive(void *ctx, uint8_t *p, size_t capacity, unsigned ms, size_t *n)
{
    (void)ctx;
    (void)ms;
    if (!midi_length) return ZOIB_ETIMEDOUT;
    assert(midi_length <= capacity);
    memcpy(p, midi_reply, midi_length);
    *n = midi_length;
    midi_length = 0;
    return ZOIB_OK;
}

static uint64_t time_ms;
static zoib_result now(void *ctx, uint64_t *v) { (void)ctx; *v = time_ms; return ZOIB_OK; }
static zoib_result delay(void *ctx, unsigned ms) { (void)ctx; time_ms += ms; return ZOIB_OK; }

static const struct zoib_io io = { .send = send_frame, .receive = receive, .monotonic_ms = now, .delay_ms = delay };
static zoib_session *s;

static struct zoib_metric seen[64];
static unsigned visits;

static zoib_result collect(void *ctx, const struct zoib_metric *m)
{
    (void)ctx;
    assert(visits < sizeof seen / sizeof seen[0]);
    seen[visits++] = *m;
    return ZOIB_OK;
}

static void setup(void *udata)
{
    (void)udata;
    stock_monitor_reset();
    stock_sd_busy_reset();
    memset(&router_rx, 0, sizeof router_rx);
    memset(router_handlers, 0, sizeof router_handlers);
    router_request_length = 0;
    router_reply_length = 0;
    zmon.install = &install;
    patch();
    visits = 0;
    time_ms = 0;
    assert(zoib_init(nullptr) == ZOIB_OK);
    s = nullptr;
    assert(zoib_create(&io, 500, 1, &s) == ZOIB_OK);
}

static void teardown(void *udata)
{
    (void)udata;
    zoib_destroy(s);
}

static zoib_result read_raw(unsigned index, unsigned first, struct reply *r)
{
    uint8_t args[ZMET_READ_ARGS] = { 'T', 'E', 'S', 'T' };
    put16(args + 8, index);
    put16(args + 10, first);
    return request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_READ, args, sizeof args, r);
}

TEST every_value_in_table_order_with_instance_positions(void)
{
    ASSERT_RC(ZOIB_OK, zoib_metrics(s, nullptr, collect, nullptr));
    ASSERT_EQ_FMT(PACKAGE_RECORDS + 2u * (INSTANCES - OTHERS), visits, "%u");
    unsigned at = 0;
    for (unsigned r = 0; r < RECORDS; ++r) {
        const struct zmetric *m = &table[r];
        if (m->scope == ZMET_PACKAGE) {
            const struct zoib_metric *v = &seen[at++];
            ASSERT_STRN_EQ(m->name, v->name.text, 8);
            ASSERT_STR_EQ("TEST", v->package.text);
            ASSERT_EQ(0, v->instance);
            uint32_t want = (MetricForm)m->form == MetricForm::Function ? 42 : *m->at.variable;
            ASSERT_EQ_FMT(want, v->raw, "%u");
            char text[16];
            snprintf(text, sizeof text, "%u", want);
            ASSERT_STR_EQ(text, v->value.text);
            continue;
        }
        for (unsigned i = 0; i < INSTANCES; ++i) {
            if (!ours(i)) continue;
            const struct zoib_metric *v = &seen[at++];
            ASSERT_STRN_EQ(m->name, v->name.text, 8);
            ASSERT(v->instance);
            ASSERT_EQ_FMT(module_of(i), v->module, "%u");
            ASSERT_EQ_FMT((unsigned)insts[i].page, v->page, "%u");
            ASSERT_EQ_FMT((unsigned)insts[i].key, v->cell, "%u");
            ASSERT_EQ_FMT((MetricForm)m->form == MetricForm::Function ? where(&insts[i]) : 1000 + i, v->raw, "%u");
        }
    }
    PASS();
}

TEST filter_is_part_of_package_dot_name_ignoring_case(void)
{
    ASSERT_RC(ZOIB_OK, zoib_metrics(s, "st.COU", collect, nullptr));
    ASSERT_EQ_FMT(1u, visits, "%u");
    ASSERT_STR_EQ("counter", seen[0].name.text);
    visits = 0;
    ASSERT_RC(ZOIB_OK, zoib_metrics(s, "test.lev", collect, nullptr));
    ASSERT_EQ_FMT((unsigned)(INSTANCES - OTHERS), visits, "%u");
    visits = 0;
    ASSERT_RC(ZOIB_OK, zoib_metrics(s, "nothing", collect, nullptr));
    ASSERT_EQ_FMT(0u, visits, "%u");
    PASS();
}

TEST unknown_type_is_hex(void)
{
    table[record("abcdefgh")].format = ZMET_VERSION | 9 << 4;
    ASSERT_RC(ZOIB_OK, zoib_metrics(s, "abcdefgh", collect, nullptr));
    ASSERT_EQ_FMT(1u, visits, "%u");
    ASSERT_EQ(9u, seen[0].type);
    ASSERT_STR_EQ("0xfffffffe", seen[0].value.text);
    PASS();
}

TEST unknown_record_version_is_skipped_and_refused(void)
{
    unsigned r = record("counter");
    table[r].format = 2 | ZMET_UINT32 << 4;
    ASSERT_RC(ZOIB_OK, zoib_metrics(s, "counter", collect, nullptr));
    ASSERT_EQ_FMT(0u, visits, "%u");
    struct reply reply;
    ASSERT_RC(ZOIB_EVERSION, read_raw(r, 0, &reply));
    PASS();
}

TEST odd_records_are_refused(void)
{
    static const uint32_t far = 1;
    unsigned answer_at = record("answer"), counter_at = record("counter"), where_at = record("where");
    struct zmetric *a = &table[answer_at], *c = &table[counter_at], *w = &table[where_at];
    struct reply r;

    a->at.function = (uint32_t (*)(void))((uintptr_t)test_package.image + test_package.text);
    ASSERT_RC(ZOIB_EBADMSG, read_raw(answer_at, 0, &r));
    a->form = 3;
    ASSERT_RC(ZOIB_EBADMSG, read_raw(answer_at, 0, &r));
    c->at.variable = 0;
    ASSERT_RC(ZOIB_EBADMSG, read_raw(counter_at, 0, &r));
    c->at.variable = (const uint32_t *)((uintptr_t)&far + 1);
    ASSERT_RC(ZOIB_EBADMSG, read_raw(counter_at, 0, &r));
    c->scope = 0;
    ASSERT_RC(ZOIB_EBADMSG, read_raw(counter_at, 0, &r));
    w->at.instance = (uint32_t (*)(zinst_t *))((uintptr_t)test_package.image - 2);
    ASSERT_RC(ZOIB_EBADMSG, read_raw(where_at, 0, &r));
    PASS();
}

TEST instances_bind_through_their_spec(void)
{
    unsigned level = record("level"), where_at = record("where");
    struct reply r;
    ASSERT_EQ_FMT(level + 1, where_at, "%u");
    insts[1].desc = 0;  /* not ours */
    ASSERT_RC(ZOIB_OK, read_raw(level, ZMET_READ_MAX, &r));
    ASSERT_EQ_FMT(1u + (OWN - 1 - ZMET_READ_MAX) * ZMET_ENTRY_BYTES, r.size, "%u");
    insts[1].desc = &spec.vdesc;
    spec.nmetrics = 1;  /* where is outside the slice */
    ASSERT_RC(ZOIB_OK, read_raw(where_at, 0, &r));
    ASSERT_EQ_FMT(1u, r.size, "%u");
    ASSERT_RC(ZOIB_OK, read_raw(level, 0, &r));
    ASSERT_EQ_FMT(1u + ZMET_READ_MAX * ZMET_ENTRY_BYTES, r.size, "%u");
    spec.nmetrics = RECORDS - level + 1;  /* past the table end */
    ASSERT_RC(ZOIB_OK, read_raw(level, 0, &r));
    ASSERT_EQ_FMT(1u, r.size, "%u");
    spec.nmetrics = 2;
    spec.metrics = (const struct zmetric *)((uintptr_t)&table[level] + 4);
    ASSERT_RC(ZOIB_OK, read_raw(level, 0, &r));  /* between records */
    ASSERT_EQ_FMT(1u, r.size, "%u");
    PASS();
}

TEST odd_instances_are_refused(void)
{
    unsigned level = record("level");
    struct reply r;
    insts[1].state = 0;
    ASSERT_RC(ZOIB_EBADMSG, read_raw(level, 0, &r));
    insts[1].state = &states[1];
    table[level].at.offset = 0x10000;
    ASSERT_RC(ZOIB_EBADMSG, read_raw(level, 0, &r));
    table[level].at.offset = offsetof(struct state, level);
    nodes[5].item = 0;
    ASSERT_RC(ZOIB_EBADMSG, read_raw(level, 0, &r));
    nodes[5].item = &insts[5];
    nodes[INSTANCES - 1].next = &nodes[2];
    ASSERT_RC(ZOIB_ELIMIT, read_raw(level, 0, &r));
    nodes[INSTANCES - 1].next = 0;
    fw_load_state = 1;
    ASSERT_RC(ZOIB_EBUSY, read_raw(level, 0, &r));
    fw_load_state = 0;
    stock_graph_busy = 1;
    ASSERT_RC(ZOIB_EBUSY, read_raw(level, 0, &r));
    PASS();
}

TEST instance_pages_end_short(void)
{
    struct reply r;
    unsigned level = record("level");
    ASSERT_RC(ZOIB_OK, read_raw(level, 0, &r));
    ASSERT_EQ_FMT(1u + ZMET_READ_MAX * ZMET_ENTRY_BYTES, r.size, "%u");
    ASSERT_RC(ZOIB_OK, read_raw(level, ZMET_READ_MAX, &r));
    ASSERT_EQ_FMT(1u + (OWN - ZMET_READ_MAX) * ZMET_ENTRY_BYTES, r.size, "%u");
    ASSERT_RC(ZOIB_OK, read_raw(level, OWN, &r));
    ASSERT_EQ_FMT(1u, r.size, "%u");
    PASS();
}

TEST malformed_requests_are_refused(void)
{
    struct reply r;
    uint8_t args[ZMET_READ_ARGS + 1] = { 'N', 'O', 'N', 'E' };
    ASSERT_RC(ZOIB_ENOENT, request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_READ, args, ZMET_READ_ARGS, &r));
    ASSERT_RC(ZOIB_EINVAL, request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_READ, args, ZMET_READ_ARGS + 1, &r));
    ASSERT_RC(ZOIB_EINVAL, request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_LIST, args, ZMET_LIST_ARGS - 1, &r));
    ASSERT_RC(ZOIB_EVERSION, request(s, ZMET_SERVICE, ZMET_PROTO + 1, ZMET_LIST, args, ZMET_LIST_ARGS, &r));
    ASSERT_RC(ZOIB_ENOTSUP, request(s, ZMET_SERVICE, ZMET_PROTO, 3, args, 0, &r));
    ASSERT_RC(ZOIB_ENOENT, read_raw(RECORDS, 0, &r));
    ASSERT_RC(ZOIB_EINVAL, read_raw(record("counter"), 1, &r));
    PASS();
}

TEST list_pages_records_then_ends(void)
{
    struct reply r;
    uint8_t args[ZMET_LIST_ARGS] = {};
    ASSERT_RC(ZOIB_OK, request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_LIST, args, sizeof args, &r));
    ASSERT_EQ_FMT(ZMET_LIST_HEADER + ZMET_LIST_MAX * ZMET_LIST_BYTES, r.size, "%u");
    ASSERT_EQ_FMT(RECORDS, get16(r.data + 8), "%u");
    put16(args + 2, ZMET_LIST_MAX);
    ASSERT_RC(ZOIB_OK, request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_LIST, args, sizeof args, &r));
    ASSERT_EQ_FMT(ZMET_LIST_HEADER + (RECORDS - ZMET_LIST_MAX) * ZMET_LIST_BYTES, r.size, "%u");
    put16(args, 1);
    put16(args + 2, 0);
    ASSERT_RC(ZOIB_OK, request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_LIST, args, sizeof args, &r));
    ASSERT_EQ_FMT(ZMET_LIST_HEADER, r.size, "%u");
    ASSERT_MEM_EQ("EMPTY\0\0\0", r.data, 8);
    put16(args, 2);
    ASSERT_RC(ZOIB_OK, request(s, ZMET_SERVICE, ZMET_PROTO, ZMET_LIST, args, sizeof args, &r));
    ASSERT_EQ_FMT(0u, r.size, "%u");
    PASS();
}

SUITE(reader)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(every_value_in_table_order_with_instance_positions);
    RUN_TEST(filter_is_part_of_package_dot_name_ignoring_case);
    RUN_TEST(unknown_type_is_hex);
    RUN_TEST(unknown_record_version_is_skipped_and_refused);
    RUN_TEST(odd_records_are_refused);
    RUN_TEST(instances_bind_through_their_spec);
    RUN_TEST(odd_instances_are_refused);
    RUN_TEST(instance_pages_end_short);
    RUN_TEST(malformed_requests_are_refused);
    RUN_TEST(list_pages_records_then_ends);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(reader);
    GREATEST_MAIN_END();
}
