/* Exercise the public patch library with a scripted libzoib peer. */
#include "zoibpatch.h"
#include <cstring>
#include "test.h"

TEST compiled_reference_includes_pedal_only_modules(void)
{
    ASSERT_EQ(ZOIBPATCH_ABI_VERSION, zoibpatch_abi_version());
    size_t n;
    auto *types = zoibpatch_catalogue(&n);
    ASSERT(n && types);
    zoibpatch_layout l;
    for (size_t i = 0; i < n; ++i) {
        ASSERT_EQ(types + i, zoibpatch_reference(types[i].code));
        if (types[i].help) ASSERT(types[i].help[0] != ' ');
        ASSERT_RC(ZOIB_OK, zoibpatch_preview(types + i, nullptr, &l));
    }
    ASSERT(!zoibpatch_reference(87));
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(zoibpatch_reference(ZOIB_CUSTOM_TYPE | 9), nullptr, &l));
    ASSERT(!strcmp(l.type->name, "IR Room") && l.cells == 3 && l.jacks[2].audio);
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(zoibpatch_reference(ZOIB_CUSTOM_TYPE | 14), nullptr, &l));
    ASSERT(!strcmp(l.type->name, "NAM") && l.cells == 2 && l.jacks[0].input);
    PASS();
}

TEST optional_inputs_match_module_defaults(void)
{
    zoibpatch_layout l;
    auto *sync = zoibpatch_reference(ZOIB_CUSTOM_TYPE | 4);
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(sync, nullptr, &l));
    ASSERT(l.cells == 1 && l.jacks[0].index == 2);
    l.options[5] = l.options[6] = 1;
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(sync, l.options, &l));
    ASSERT(l.cells == 3 && l.jacks[0].initial == 32768 && l.jacks[1].initial == 32768);
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(zoibpatch_reference(ZOIB_CUSTOM_TYPE | 17), nullptr, &l));
    ASSERT(l.cells == 1 && l.jacks[0].input && l.jacks[0].audio);
    auto *head = zoibpatch_reference(ZOIB_CUSTOM_TYPE | 18);
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(head, nullptr, &l));
    ASSERT(l.cells == 2 && l.jacks[0].initial == 16384 && l.jacks[1].index == 3);
    for (unsigned sync = 0; sync < 2; ++sync) {
        for (unsigned heads = 1; heads <= 8; ++heads) {
            l.options[1] = sync;
            l.options[2] = heads - 1;
            ASSERT_RC(ZOIB_OK, zoibpatch_preview(head, l.options, &l));
            ASSERT_EQ((heads == 1 ? 2u : 4u) - sync, l.cells);
            if (heads > 1) {
                ASSERT_EQ(1, l.jacks[1 - sync].index);
                ASSERT_EQ(2, l.jacks[2 - sync].index);
            }
            const auto &out = l.jacks[l.cells - 1];
            ASSERT(out.index == 3 && out.audio && !out.input);
        }
    }
    PASS();
}

TEST partial_options_respect_save_limit(void)
{
    auto *seq = zoibpatch_reference(4);
    zoibpatch_layout l;
    zoib_node node{.code = 4};
    node.options[0] = 31;
    zoib_edit edit{};
    edit.mask = 2;
    edit.options[1] = 6;
    ASSERT_RC(ZOIB_OK, zoibpatch_preview_edit(seq, &node, &edit, &l));
    ASSERT(l.options[0] == 31 && l.options[1] == 6);
    edit.options[1] = 7;
    ASSERT_RC(ZOIB_EOPTIONS, zoibpatch_preview_edit(seq, &node, &edit, &l));
    ASSERT_RC(ZOIB_OK, zoibpatch_preview_edit(seq, nullptr, &edit, &l));
    ASSERT_EQ(seq->options[0].initial, l.options[0]);
    edit.mask = 1u << seq->count;
    ASSERT_RC(ZOIB_EOPTIONS, zoibpatch_preview_edit(seq, nullptr, &edit, &l));
    PASS();
}

TEST file_index_is_not_cell_offset(void)
{
    zoibpatch_layout l;
    auto *osc = zoibpatch_reference(14);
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

TEST regeneration_is_a_level(void)
{
    zoibpatch_layout l;
    ASSERT_RC(ZOIB_OK, zoibpatch_preview(zoibpatch_reference(69), nullptr, &l));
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
    zoib_observation observed{.revision = 1, .values = 100};
    zoib_node node{.id = 42};
    zoib_jack ports[2]{{.name = {"level"}, .input = 1}, {.name = {"output"}, .port = {.jack = 3}}};
    unsigned jack_count = 1;
    const zoib_type *extra = nullptr;
    zoib_parameter param{.value = 100};
    unsigned graphs = 0, downloads = 0, inventories = 0;
    bool fail = false;
    bool reload = false, empty = false;
};

zoib_result zoib_patch_types(zoib_patch *p, zoib_type_fn visit, void *ctx)
{
    ++p->inventories;
    zoib_type iq{.name = {"I/Q"}, .code = ZOIB_CUSTOM_TYPE | 15};
    if (auto rc = visit(ctx, &iq)) return rc;
    if (p->fail) return ZOIB_EREVISION;
    if (p->extra) if (auto rc = visit(ctx, p->extra)) return rc;
    zoib_type other{.name = {"other"}, .code = ZOIB_CUSTOM_TYPE | 16};
    return visit(ctx, &other);
}

TEST inventory_is_lazy_and_failed_reload_is_not_published(void)
{
    zoib_patch p;
    zoibpatch_model *m;
    const zoibpatch_inventory *inventory;
    ASSERT_RC(ZOIB_OK, zoibpatch_create(&p, &m));
    auto read = [&] { return zoibpatch_inventory_read(m, ZOIBPATCH_CACHED, &inventory); };
    ASSERT_RC(ZOIB_OK, read());
    ASSERT_RC(ZOIB_OK, read());
    ASSERT_EQ(1u, p.inventories);
    ASSERT_EQ(2u, inventory->count);
    ASSERT_EQ(zoibpatch_reference(271), zoibpatch_lookup(inventory, 271)->reference);
    ASSERT(!zoibpatch_lookup(inventory, 272)->reference);
    ASSERT(!zoibpatch_lookup(inventory, 270));
    p.fail = true;
    ASSERT_RC(ZOIB_EREVISION, zoibpatch_inventory_read(m, ZOIBPATCH_RELOAD, &inventory));
    p.fail = false;
    ASSERT_RC(ZOIB_OK, read());
    ASSERT_EQ(3u, p.inventories);
    ASSERT_EQ(2u, inventory->count);
    zoibpatch_destroy(m);
    PASS();
}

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
        g.node_count = 1;
        g.jack_count = p->jack_count;
        g.nodes = &p->node;
        g.jacks = p->ports;
    }
    return visit(ctx, &g);
}

zoib_result zoib_patch_params_with_hash(zoib_patch *p, zoib_param_fn visit, void *ctx, uint32_t *hash)
{
    ++p->downloads;
    // The fake uses the single knob's raw value as its fingerprint.
    *hash = p->empty ? 0 : p->param.value;
    if (p->reload) ++p->observed.revision;
    return p->empty ? ZOIB_OK : visit(ctx, &p->param);
}

TEST live_options_and_receiver_select_the_curve(void)
{
    auto *lfo = zoibpatch_reference(5);
    zoib_type type{.name = {"lfo"}, .code = 5, .count = (uint8_t)lfo->count};
    for (unsigned i = 0; i < type.count; ++i) {
        strcpy(type.options[i].name.text, lfo->options[i].name);
        type.options[i].count = lfo->options[i].count;
    }
    zoib_patch p;
    p.extra = &type;
    p.node.name = {"renamed"};
    p.node.code = 5;
    p.jack_count = 2;
    p.ports[0].name = p.param.jack = {"cv control"};
    zoibpatch_model *m;
    ASSERT_RC(ZOIB_OK, zoibpatch_create(&p, &m));
    const zoibpatch_view *v;
    zoibpatch_description d;
    zoibpatch_jack j;
    uint16_t word;
    auto poll = [&] { ++p.observed.revision; return zoibpatch_poll(m, ZOIBPATCH_POLL, &v, nullptr); };
    auto describe = [&] { return zoibpatch_describe(m, v->modules, &d); };
    auto resolve = [&] { return zoibpatch_resolve(m, v->params, &j); };
    ASSERT_RC(ZOIB_OK, poll());
    zoibpatch_module copy = *v->modules;
    ASSERT_RC(ZOIB_EINVAL, zoibpatch_describe(m, &copy, &d));
    ASSERT_RC(ZOIB_EINVAL, zoibpatch_resolve(m, &p.param, &j));
    ASSERT_EQ(0u, p.inventories);
    p.fail = true;
    ASSERT_RC(ZOIB_EREVISION, resolve());
    p.fail = false;
    ASSERT_RC(ZOIB_OK, describe());
    ASSERT(d.type && d.type->code == 5 && d.layout.type == lfo && d.layout.jack_count == 2);
    ASSERT_RC(ZOIB_OK, resolve());
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    ASSERT_EQ(25877, word);

    p.node.options[3] = 2;
    p.ports[0].name = {"cv (linear)"};
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT_RC(ZOIB_OK, resolve()); // stale PARAMS label
    ASSERT_RC(ZOIB_ENOTSUP, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    p.param.jack = {"cv (linear)"};
    p.ports[1].audio = 1; // Even a different output invalidates the descriptor.
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT_RC(ZOIB_OK, describe());
    ASSERT(d.type && !d.layout.type && !d.layout.jack_count);
    ASSERT_RC(ZOIB_OK, resolve());
    ASSERT_RC(ZOIB_ENOTSUP, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    p.ports[1].audio = 0;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT_RC(ZOIB_OK, describe());
    ASSERT(d.layout.type == lfo && d.layout.options[3] == 2);
    ASSERT_RC(ZOIB_OK, resolve());
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    ASSERT_EQ(5461, word);
    ASSERT_EQ(2u, p.inventories); // failed read and one shared successful read

    const zoibpatch_inventory *inventory;
    type.options[3].count++;
    ASSERT_RC(ZOIB_OK, zoibpatch_inventory_read(m, ZOIBPATCH_RELOAD, &inventory));
    ASSERT_RC(ZOIB_OK, describe());
    ASSERT(d.type && !d.layout.type);
    ASSERT_RC(ZOIB_OK, resolve());
    ASSERT_RC(ZOIB_ENOTSUP, zoibpatch_encode(&j, ZOIBPATCH_MS, 300, &word));
    p.extra = nullptr;
    ASSERT_RC(ZOIB_OK, zoibpatch_inventory_read(m, ZOIBPATCH_RELOAD, &inventory));
    ASSERT_RC(ZOIB_OK, describe());
    ASSERT(!d.type && !d.layout.type);
    ASSERT_RC(ZOIB_OK, resolve());
    ASSERT_RC(ZOIB_OK, zoibpatch_encode(&j, ZOIBPATCH_PERCENT, 50, &word));
    ASSERT_EQ(32768, word);
    zoibpatch_destroy(m);
    PASS();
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
    ASSERT_EQ(v->modules, zoibpatch_find(v, 42));
    ASSERT_EQ(v->modules, zoibpatch_owner(v, p.ports[0].port));
    ASSERT_EQ(1u, zoibpatch_width(v->modules));
    ASSERT_EQ(v->modules->jacks, zoibpatch_jack_at(v, p.ports[0].port));
    ASSERT_EQ(v->params, zoibpatch_parameter(v, &p.param.address));
    auto knob = p.param.address;
    knob.second = {1, 2, 3};
    ASSERT_EQ(v->params, zoibpatch_parameter(v, &knob));
    p.observed.page = 2;
    p.param.display = {"new text"};
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(!d.reset && d.focus && !d.param_count && !v->params[0].display.text[0]);
    ASSERT_EQ(1u, p.downloads);
    ASSERT_RC(ZOIB_OK, zoibpatch_poll(m, ZOIBPATCH_REFRESH_VALUES, &v, &d));
    ASSERT(!d.param_count && !strcmp(v->params[0].display.text, "new text"));
    // A turn and return between identical observations must not poison the cache.
    p.param.value = 200;
    ASSERT_RC(ZOIB_OK, zoibpatch_poll(m, ZOIBPATCH_REFRESH_VALUES, &v, &d));
    ASSERT_EQ(200u, v->observed.values);
    ASSERT(d.param_count == 1 && d.params[0].value == v->params && v->params[0].value == 200);
    p.param.value = 100;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(d.param_count == 1 && d.params[0].value->value == 100);
    p.observed.values = p.param.value = 300;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(d.param_count == 1 && d.params[0].value->value == 300);
    unsigned downloads = p.downloads;
    ASSERT_RC(ZOIB_OK, poll());
    ASSERT(!d.param_count && p.downloads == downloads);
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
    ASSERT(!zoibpatch_find(v, 42) && !zoibpatch_parameter(v, &p.param.address));
    ASSERT_EQ(0u, p.inventories);
    zoibpatch_destroy(m);
    PASS();
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_TEST(compiled_reference_includes_pedal_only_modules);
    RUN_TEST(optional_inputs_match_module_defaults);
    RUN_TEST(partial_options_respect_save_limit);
    RUN_TEST(inventory_is_lazy_and_failed_reload_is_not_published);
    RUN_TEST(file_index_is_not_cell_offset);
    RUN_TEST(live_options_and_receiver_select_the_curve);
    RUN_TEST(regeneration_is_a_level);
    RUN_TEST(move_can_reuse_its_own_cells);
    RUN_TEST(poll_publishes_only_complete_revisions);
    GREATEST_MAIN_END();
}
