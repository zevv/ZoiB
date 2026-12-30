/* Patch graph reader (libzoib patch/graph.cc) on a fake snapshot reply.
 * A saved audio cable survives when a missing custom module is replaced
 * by the proxy. The saved instance name need not match the jack name. */
#include <assert.h>
#include "snapshot.h"
#include "test.h"

struct image {
    uint8_t revision[4], source[ZPM_NODE_SIZE], source_name[3], output[5];
    uint8_t target[ZPM_NODE_SIZE], target_name[6], input[4], label[11], wire[9];
};
static const struct image saved = {
    {1}, {ZPM_NODE, 1, 0, 0, 0, 1}, "in", {ZPM_JACK, 0, 0, 1},
    {ZPM_NODE, 2, 0, 0, 0, 14, 1, 0, 16, 0, 0, 0, 0, 0, 0, 0, 0, 14}, "model",
    {ZPM_JACK, 0, 1, 0}, "unknown fn", {ZPM_WIRE, 0, 0, 0, 0, 16, 0, 0x10, 0x27}
};
static struct image graph;

zoib_result patch_snapshot(zoib_patch *patch, PatchOp op, struct reply *r)
{
    (void)patch;
    assert(op == PatchOp::Graph);
    *r = {(const uint8_t *)&graph, sizeof graph};
    return ZOIB_OK;
}

/* Reuse the same reply buffer, just like the live session. */
static uint8_t second_code;
zoib_result patch_type_page(zoib_patch *patch, uint32_t previous, struct reply *page, uint32_t *next)
{
    (void)patch;
    static uint8_t data[ZPM_TYPE_SIZE + 2];
    assert(previous <= 1);
    data[0] = previous ? second_code : 1;
    data[ZPM_TYPE_SIZE] = previous ? 'b' : 'a';
    *page = {data, sizeof data};
    *next = previous ? 0 : 1;
    return ZOIB_OK;
}

static struct {
    unsigned visits;
    size_t wire_count, jack_count;
    unsigned strength, audio[2];
} seen;

static zoib_result visit(void *ctx, const struct zoib_graph *g)
{
    (void)ctx;
    ++seen.visits;
    seen.wire_count = g->wire_count;
    seen.jack_count = g->jack_count;
    if (g->wire_count) seen.strength = g->wires[0].strength;
    for (size_t i = 0; i < 2 && i < g->jack_count; ++i) seen.audio[i] = g->jacks[i].audio;
    return ZOIB_OK;
}

static void setup(void *udata)
{
    (void)udata;
    graph = saved;
    memset(&seen, 0, sizeof seen);
}

static zoib_result read_graph(void) { return zoib_patch_graph((zoib_patch *)&graph, visit, nullptr); }

TEST proxy_keeps_saved_audio_cable(void)
{
    ASSERT_RC(ZOIB_OK, read_graph());
    ASSERT_EQ_FMT(1u, seen.visits, "%u");
    ASSERT_EQ_FMT((size_t)1, seen.wire_count, "%zu");
    ASSERT_EQ_FMT(10000u, seen.strength, "%u");
    ASSERT_EQ_FMT((size_t)2, seen.jack_count, "%zu");
    ASSERT(seen.audio[0]);
    ASSERT_FALSE(seen.audio[1]);
    PASS();
}

TEST stock_module_with_same_jack_label_is_rejected(void)
{
    graph.target[6] = 0; /* Stock module with the same jack label. */
    ASSERT_RC(ZOIB_EBADMSG, read_graph());
    ASSERT_EQ_FMT(0u, seen.visits, "%u");
    PASS();
}

TEST ordinary_custom_cv_input_is_rejected(void)
{
    graph.label[0] = 'x'; /* Ordinary custom CV input. */
    ASSERT_RC(ZOIB_EBADMSG, read_graph());
    ASSERT_EQ_FMT(0u, seen.visits, "%u");
    PASS();
}

TEST cable_to_non_input_is_rejected(void)
{
    graph.input[2] = 0; /* Not an input. */
    ASSERT_RC(ZOIB_EBADMSG, read_graph());
    ASSERT_EQ_FMT(0u, seen.visits, "%u");
    PASS();
}

SUITE(proxy_cable)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(proxy_keeps_saved_audio_cable);
    RUN_TEST(stock_module_with_same_jack_label_is_rejected);
    RUN_TEST(ordinary_custom_cv_input_is_rejected);
    RUN_TEST(cable_to_non_input_is_rejected);
}

static zoib_result visit_type(void *ctx, const struct zoib_type *type)
{
    unsigned *count = (unsigned int *)ctx;
    unsigned i = (*count)++;
    return i < 2 && type->code == i + 1 && type->name.text[0] == "ab"[i] ? ZOIB_OK : ZOIB_EIO;
}

TEST borrowed_pages_survive_next_request(void)
{
    unsigned count = 0;
    second_code = 2;
    ASSERT_RC(ZOIB_OK, zoib_patch_types((zoib_patch *)&graph, visit_type, &count));
    ASSERT_EQ_FMT(2u, count, "%u");
    PASS();
}

TEST late_duplicate_rejects_entire_catalogue(void)
{
    unsigned count = 0;
    second_code = 1;
    ASSERT_RC(ZOIB_EBADMSG, zoib_patch_types((zoib_patch *)&graph, visit_type, &count));
    ASSERT_EQ_FMT(0u, count, "%u");
    PASS();
}

SUITE(catalogue)
{
    RUN_TEST(borrowed_pages_survive_next_request);
    RUN_TEST(late_duplicate_rejects_entire_catalogue);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(proxy_cable);
    RUN_SUITE(catalogue);
    GREATEST_MAIN_END();
}
