/* Exercise the public patch library with a scripted libzoib peer. */
#include "zoibpatch.h"
#include <cstring>
#include "test.h"

static const zoibpatch_type *spec(unsigned code)
{
    size_t n;
    auto *types = zoibpatch_catalogue(&n);
    for (size_t i = 0; i < n; ++i) if (types[i].code == code) return &types[i];
    return nullptr;
}

TEST file_index_is_not_cell_offset(void)
{
    zoibpatch_layout l;
    auto *osc = spec(14);
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(osc, nullptr, &l));
    ASSERT_EQ(2u, l.cells);
    ASSERT_EQ(3, l.jacks[1].index);
    uint16_t word;
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&l.jacks[0], ZOIBPATCH_HZ, 440, &word));
    ASSERT_EQ(26214, word);
    ASSERT_RC(ZOIB_ENOTSUP, zoibpatch_encode(&l.jacks[1], ZOIBPATCH_HZ, 440, &word));
    l.options[1] = 1;
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(osc, l.options, &l));
    ASSERT_EQ(3u, l.cells);
    ASSERT_EQ(1, l.jacks[1].index);
    ASSERT_EQ(3, l.jacks[2].index);
    l.options[1] = 2;
    ASSERT_RC(ZOIB_EOPTIONS, zoibpatch_preview(osc, l.options, &l));
    PASS();
}

TEST live_options_and_receiver_select_the_curve(void)
{
    auto *lfo = spec(5);
    zoib_type type{.name = {"lfo"}, .code = 5, .count = (uint8_t)lfo->count};
    for (unsigned i = 0; i < type.count; ++i) {
        strcpy(type.options[i].name.text, lfo->options[i].name);
        type.options[i].count = lfo->options[i].count;
    }
    ASSERT_EQ(lfo, zoibpatch_match(&type));
    zoib_node node{.name = {"renamed"}, .code = 5};
    zoib_parameter p{.jack = {"cv control"}};
    zoibpatch_jack j;
    uint16_t word;
    ASSERT_RC(ZOIB_OK, zoibpatch_resolve(&node, &type, &p, &j));
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    ASSERT_EQ(25877, word);
    node.options[3] = 2;
    ASSERT_RC(ZOIB_OK, zoibpatch_resolve(&node, &type, &p, &j));
    ASSERT_RC(ZOIB_ENOTSUP, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    p.jack = {"cv (linear)"};
    ASSERT_RC(ZOIB_OK, zoibpatch_resolve(&node, &type, &p, &j));
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    ASSERT_EQ(5461, word);
    type.options[3].count++;
    ASSERT(!zoibpatch_match(&type));
    ASSERT_RC(ZOIB_OK, zoibpatch_resolve(&node, &type, &p, &j));
    ASSERT_RC(ZOIB_ENOTSUP, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&j, ZOIBPATCH_PERCENT, 50, &word));
    ASSERT_EQ(32768, word);
    PASS();
}

TEST regeneration_is_a_level(void)
{
    zoibpatch_layout l;
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(spec(69), nullptr, &l));
    auto &j = l.jacks[2];
    ASSERT_EQ(5, j.index);
    uint16_t word;
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&j, ZOIBPATCH_DB, -6, &word));
    ASSERT_EQ(32846, word);
    ASSERT_RC(ZOIB_ENOTSUP, zoibpatch_encode(&j, ZOIBPATCH_MS, 100, &word));
    PASS();
}

TEST move_can_reuse_its_own_cells(void)
{
    zoibpatch_module modules[] = {{{.id = 1}, 7}, {{.id = 2, .key = 7}, 3}};
    zoibpatch_view view{.module_count = 2, .modules = modules};
    zoibpatch_grid grid;
    uint8_t key;
    ASSERT_RC(ZOIB_OK, zoibpatch_grid_read(&view, 0, 0, &grid));
    ASSERT_RC(ZOIB_EPLACEMENT, zoibpatch_place(&grid, 31, &key));
    ASSERT_RC(ZOIB_OK, zoibpatch_grid_read(&view, 0, 2, &grid));
    ASSERT_RC(ZOIB_OK, zoibpatch_place(&grid, 31, &key));
    ASSERT_EQ(7, key);
    modules[1].node.key = 6;
    ASSERT_RC(ZOIB_EPLACEMENT, zoibpatch_grid_read(&view, 0, 0, &grid));
    modules[1].node.key = 38;
    ASSERT_RC(ZOIB_EPLACEMENT, zoibpatch_grid_read(&view, 0, 0, &grid));
    PASS();
}

struct zoib_patch {
    zoib_observation observed{.revision = 1};
    zoib_node node{.id = 42};
    zoib_jack jack{.name = {"level"}, .input = 1};
    zoib_parameter param{.value = 100};
    unsigned graphs = 0, downloads = 0;
    bool turn = false, reload = false, empty = false;
};

zoib_result zoib_patch_observe(zoib_patch *p, zoib_observation *o)
{
    *o = p->observed;
    return ZOIB_OK;
}

zoib_result zoib_patch_graph(zoib_patch *p, zoib_graph_fn visit, void *ctx)
{
    ++p->graphs;
    zoib_graph g{.revision = p->observed.revision};
    if (!p->empty) {
        g.node_count = g.jack_count = 1;
        g.nodes = &p->node;
        g.jacks = &p->jack;
    }
    return visit(ctx, &g);
}

zoib_result zoib_patch_params(zoib_patch *p, zoib_param_fn visit, void *ctx)
{
    ++p->downloads;
    if (p->turn) ++p->observed.values;
    if (p->reload) ++p->observed.revision;
    return p->empty ? ZOIB_OK : visit(ctx, &p->param);
}

TEST poll_publishes_only_complete_revisions(void)
{
    zoib_patch p;
    zoibpatch_model *m;
    ASSERT_RC(ZOIB_OK, zoibpatch_create(&p, &m));
    const zoibpatch_view *v;
    zoibpatch_changes d;
    auto poll = [&] { return zoibpatch_poll(m, ZOIBPATCH_POLL, &v, &d); };
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(d.reset && v->module_count == 1 && v->param_count == 1);
    p.observed.page = 2;
    p.param.display = {"new text"};
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(!d.reset && d.focus && !d.param_count && !v->params[0].display.text[0]);
    ASSERT_EQ(1u, p.downloads);
    ASSERT_RC(ZOIB_OK, zoibpatch_poll(m, ZOIBPATCH_REFRESH_VALUES, &v, &d));
    ASSERT(!d.param_count && !strcmp(v->params[0].display.text, "new text"));
    p.turn = true;
    ++p.observed.values;
    p.param.value = 200;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(d.param_count == 1 && d.params[0].value == v->params && v->params[0].value == 200);
    p.turn = false;
    --p.observed.values; // turned back during the download
    p.param.value = 100;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(d.param_count == 1 && d.params[0].value->value == 100);
    ASSERT_EQ(1u, p.graphs);
    p.reload = true;
    ++p.observed.values;
    ASSERT_RC(ZOIB_EREVISION, poll());
    p.reload = false;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(d.reset && p.graphs == 2);
    ++p.observed.revision;
    p.node.color = 3;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(d.module_count == 1 && d.modules[0] == v->modules && d.modules[0]->node.color == 3);
    p.empty = true;
    ++p.observed.revision;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(!v->module_count && !v->param_count && d.removed_module_count == 1 && d.removed_modules[0] == 42);
    ASSERT(d.param_count == 1 && !d.params[0].value);
    zoibpatch_destroy(m);
    PASS();
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_TEST(file_index_is_not_cell_offset);
    RUN_TEST(live_options_and_receiver_select_the_curve);
    RUN_TEST(regeneration_is_a_level);
    RUN_TEST(move_can_reuse_its_own_cells);
    RUN_TEST(poll_publishes_only_complete_revisions);
    GREATEST_MAIN_END();
}
