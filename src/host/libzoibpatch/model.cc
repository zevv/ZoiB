/* One published view. The SDK owns the downloads only during the visits. */
#include "catalog.hh"
#include "../records.hh"
#include <algorithm>
#include <new>

using zoib::records;

namespace {
struct topology {
    records<zoibpatch_module> modules;
    zoib::storage<zoib_jack> jacks;
    uint32_t revision = 0;
};

zoib_result copy_graph(void *ctx, const zoib_graph *g)
{
    auto &dst = *static_cast<topology *>(ctx);
    if ((g->node_count && !g->nodes) || (g->jack_count && !g->jacks)) return ZOIB_EBADMSG;
    dst.revision = g->revision;
    // The SDK identifies the owner by page and key, not by array order.
    if (g->jack_count) {
        dst.jacks = zoib::allocate<zoib_jack>(g->jack_count);
        if (!dst.jacks) return ZOIB_ENOMEM;
    }
    size_t i = 0;
    for (const auto &node : std::span(g->nodes, g->node_count)) {
        size_t first = i;
        for (auto &j : std::span(g->jacks, g->jack_count)) {
            if (j.port.page != node.page || j.port.key != node.key) continue;
            if (i == g->jack_count) return ZOIB_EBADMSG;
            dst.jacks[i++] = j;
        }
        zoibpatch_module m{node, i - first, i == first ? nullptr : &dst.jacks[first]};
        if (auto rc = dst.modules.append({&m, 1})) return rc;
    }
    return i == g->jack_count ? ZOIB_OK : ZOIB_EBADMSG;
}

zoib_result collect(void *ctx, const zoib_parameter *p)
{
    return static_cast<records<zoib_parameter> *>(ctx)->append({p, 1});
}

bool same(const zoibpatch_module &a, const zoibpatch_module &b)
{
    auto &x = a.node, &y = b.node;
    if (x.page != y.page || x.key != y.key || x.code != y.code || x.color != y.color ||
        strcmp(x.name.text, y.name.text) || memcmp(x.options, y.options, sizeof x.options) ||
        a.jack_count != b.jack_count) return false;
    for (size_t i = 0; i < a.jack_count; ++i) {
        auto &j = a.jacks[i], &k = b.jacks[i];
        if (j.port.jack != k.port.jack || j.input != k.input || j.audio != k.audio ||
            strcmp(j.name.text, k.name.text)) return false;
    }
    return true;
}

bool same(const zoib_parameter &a, const zoib_parameter &b)
{
    // Display text may follow modulation with no change in knob position.
    return a.value == b.value && !strcmp(a.module.text, b.module.text) && !strcmp(a.jack.text, b.jack.text) &&
           !strcmp(a.target_module.text, b.target_module.text) && !strcmp(a.target_jack.text, b.target_jack.text);
}

const zoibpatch_module *find(std::span<const zoibpatch_module> modules, uint32_t id)
{
    for (auto &m : modules) if (m.node.id == id) return &m;
    return nullptr;
}

struct delta {
    records<uint32_t> ids;
    records<const zoibpatch_module *> modules;
    records<zoibpatch_change> params;

    zoib_result compare(const topology &old, const topology &now)
    {
        for (auto &m : old.modules.view()) {
            if (find(now.modules.view(), m.node.id)) continue;
            if (auto rc = ids.append({&m.node.id, 1})) return rc;
        }
        for (auto &m : now.modules.view()) {
            auto *prev = find(old.modules.view(), m.node.id);
            if (prev && same(*prev, m)) continue;
            auto *p = &m;
            if (auto rc = modules.append({&p, 1})) return rc;
        }
        return ZOIB_OK;
    }

    zoib_result compare(std::span<const zoib_parameter> old, std::span<const zoib_parameter> now)
    {
        size_t i = 0, j = 0;
        while (i < old.size() || j < now.size()) {
            int cmp = i == old.size() ? 1 : j == now.size() ? -1 : zoib::order(old[i].address, now[j].address);
            if (cmp || !same(old[i], now[j])) {
                zoibpatch_change change = cmp < 0 ? zoibpatch_change{old[i].address, nullptr}
                                                  : zoibpatch_change{now[j].address, &now[j]};
                if (auto rc = params.append({&change, 1})) return rc;
            }
            if (cmp <= 0) ++i;
            if (cmp >= 0) ++j;
        }
        return ZOIB_OK;
    }
};
} // namespace

struct zoibpatch_model {
    zoib_patch *patch;
    topology graph;
    records<zoib_parameter> values;
    delta changes;
    zoibpatch_view view{};
    bool reset = true;
    records<zoibpatch_available, 2 * ZOIB_CUSTOM_TYPE> available;
    zoibpatch_inventory inventory{};
    bool loaded = false;
};

zoib_result zoibpatch_create(zoib_patch *patch, zoibpatch_model **out)
{
    if (!patch || !out) return ZOIB_EINVAL;
    if (zoib_abi_version() != ZOIB_ABI_VERSION) return ZOIB_EABI;
    void *p = malloc(sizeof(zoibpatch_model));
    if (!p) return ZOIB_ENOMEM;
    *out = new (p) zoibpatch_model{.patch = patch};
    return ZOIB_OK;
}

void zoibpatch_destroy(zoibpatch_model *m)
{
    if (m) m->~zoibpatch_model();
    free(m);
}

zoib_result zoibpatch_inventory_read(zoibpatch_model *m, zoibpatch_fetch fetch, const zoibpatch_inventory **out)
{
    if (!m || !out || (fetch != ZOIBPATCH_CACHED && fetch != ZOIBPATCH_RELOAD)) return ZOIB_EINVAL;
    if (!m->loaded || fetch == ZOIBPATCH_RELOAD) {
        m->loaded = false;
        m->inventory = {};
        m->available = {};
        auto visit = [](void *ctx, const zoib_type *type) {
            zoibpatch_available entry{*type, zoibpatch::match(*type)};
            return static_cast<zoibpatch_model *>(ctx)->available.append({&entry, 1});
        };
        if (auto rc = zoib_patch_types(m->patch, visit, m)) return rc;
        auto items = m->available.view();
        m->inventory = {items.size(), items.data()};
        m->loaded = true;
    }
    *out = &m->inventory;
    return ZOIB_OK;
}

const zoibpatch_available *zoibpatch_lookup(const zoibpatch_inventory *inventory, unsigned code)
{
    if (inventory) for (auto &item : std::span(inventory->items, inventory->count))
        if (item.type.code == code) return &item;
    return nullptr;
}

const zoibpatch_module *zoibpatch_find(const zoibpatch_view *v, uint32_t id)
{
    return v ? find({v->modules, v->module_count}, id) : nullptr;
}

const zoibpatch_module *zoibpatch_owner(const zoibpatch_view *v, zoib_port p)
{
    if (v) for (auto &m : std::span(v->modules, v->module_count))
        if (m.node.page == p.page && m.node.key == p.key) return &m;
    return nullptr;
}

const zoib_jack *zoibpatch_jack_at(const zoibpatch_view *v, zoib_port p)
{
    auto *m = zoibpatch_owner(v, p);
    if (m) for (auto &j : std::span(m->jacks, m->jack_count)) if (j.port.jack == p.jack) return &j;
    return nullptr;
}

const zoib_parameter *zoibpatch_parameter(const zoibpatch_view *v, const zoib_address *a)
{
    if (!v || !a || !v->param_count) return nullptr;
    auto params = std::span(v->params, v->param_count);
    auto it = std::lower_bound(params.begin(), params.end(), *a, [](auto &p, auto &key) {
        return zoib::order(p.address, key) < 0;
    });
    return it != params.end() && !zoib::order(it->address, *a) ? &*it : nullptr;
}

static bool match_module(const zoibpatch_module &module, const zoibpatch_layout &layout)
{
    if (module.jack_count != layout.jack_count) return false;
    for (unsigned i = 0; i < layout.jack_count; ++i) {
        auto &j = module.jacks[i];
        auto &p = layout.jacks[i];
        if (j.port.jack != p.index || j.input != p.input || j.audio != p.audio || strcmp(j.name.text, p.name))
            return false;
    }
    return true;
}

zoib_result zoibpatch_describe(zoibpatch_model *m, const zoibpatch_module *module, zoibpatch_description *out)
{
    if (!m || !module || !out) return ZOIB_EINVAL;
    if (m->reset) return ZOIB_EREVISION;
    if (zoibpatch_find(&m->view, module->node.id) != module) return ZOIB_EINVAL;
    const zoibpatch_inventory *inventory;
    if (auto rc = zoibpatch_inventory_read(m, ZOIBPATCH_CACHED, &inventory)) return rc;
    auto *entry = zoibpatch_lookup(inventory, module->node.code);
    *out = {.type = entry ? &entry->type : nullptr};
    if (!entry || !entry->reference) return ZOIB_OK;
    auto rc = zoibpatch_preview(entry->reference, module->node.options, &out->layout);
    if (rc == ZOIB_EOPTIONS) return ZOIB_OK;
    if (rc) return rc;
    if (!match_module(*module, out->layout)) out->layout = {};
    return ZOIB_OK;
}

zoib_result zoibpatch_resolve(zoibpatch_model *m, const zoib_parameter *param, zoibpatch_jack *out)
{
    if (!m || !param || !out || param->address.cable) return ZOIB_EINVAL;
    if (m->reset) return ZOIB_EREVISION;
    if (zoibpatch_parameter(&m->view, &param->address) != param) return ZOIB_EINVAL;
    zoibpatch_description description{};
    if (auto *module = zoibpatch_owner(&m->view, param->address.first)) {
        if (auto rc = zoibpatch_describe(m, module, &description)) return rc;
    }
    *out = zoibpatch::knob(description.layout, *param);
    return ZOIB_OK;
}

zoib_result zoibpatch_poll(zoibpatch_model *m, zoibpatch_refresh refresh,
                           const zoibpatch_view **view, zoibpatch_changes *changes)
{
    if (!m || !view || (refresh != ZOIBPATCH_POLL && refresh != ZOIBPATCH_REFRESH_VALUES)) return ZOIB_EINVAL;
    const bool reset = std::exchange(m->reset, true); // any failed read breaks the delta chain
    const auto &last = m->view.observed;
    zoib_observation o{}, check{};
    if (auto rc = zoib_patch_observe(m->patch, &o)) return rc;
    bool graph = reset || o.revision != last.revision;
    bool params = graph || refresh == ZOIBPATCH_REFRESH_VALUES || o.values != last.values;
    topology next;
    records<zoib_parameter> values;
    if (graph) {
        if (auto rc = zoib_patch_graph(m->patch, copy_graph, &next)) return rc;
    }
    if (params) {
        // Cache the downloaded values' fingerprint, not either observation:
        // a turn and return can leave both observations equal but the snapshot different.
        if (auto rc = zoib_patch_params_with_hash(m->patch, collect, &values, &o.values)) return rc;
        if (auto rc = zoib_patch_observe(m->patch, &check)) return rc;
        if (o.revision != check.revision || (graph && o.revision != next.revision)) return ZOIB_EREVISION;
        if (check.dsp_tenths > o.dsp_tenths) {
            o.dsp_tenths = check.dsp_tenths;
            o.dsp_source = check.dsp_source;
        }
    }
    m->changes = {};
    if (changes) {
        auto &d = m->changes;
        if (!reset && graph) {
            if (auto rc = d.compare(m->graph, next)) return rc;
        }
        if (!reset && params) {
            if (auto rc = d.compare(m->values.view(), values.view())) return rc;
        }
        bool focus = o.slot != last.slot || o.page != last.page || o.selected != last.selected ||
                     memcmp(&o.focus, &last.focus, sizeof o.focus);
        *changes = {reset, focus, d.ids.view().size(), d.modules.view().size(), d.params.view().size(),
                    d.ids.view().data(), d.modules.view().data(), d.params.view().data()};
    }
    if (graph) m->graph = std::move(next);
    if (params) m->values = std::move(values);
    auto modules = m->graph.modules.view();
    m->view = {o, modules.size(), m->values.view().size(), modules.data(), m->values.view().data()};
    m->reset = false;
    *view = &m->view;
    return ZOIB_OK;
}

size_t zoibpatch_width(const zoibpatch_module *m)
{
    return !m ? 0 : m->jack_count ? m->jack_count : 1;
}

zoib_result zoibpatch_grid_read(const zoibpatch_view *view, unsigned page, uint32_t omit, zoibpatch_grid *out)
{
    if (!view || !out || page >= 64 || (view->module_count && !view->modules)) return ZOIB_EINVAL;
    *out = {};
    for (auto &m : std::span(view->modules, view->module_count)) {
        if (m.node.page != page || m.node.id == omit) continue;
        size_t width = zoibpatch_width(&m);
        if (m.node.key >= 40 || width > 40u - m.node.key) return ZOIB_EPLACEMENT;
        for (size_t i = 0; i < width; ++i) {
            auto &cell = out->cells[m.node.key + i];
            if (cell) return ZOIB_EPLACEMENT;
            cell = m.node.id;
        }
    }
    return ZOIB_OK;
}

zoib_result zoibpatch_place(const zoibpatch_grid *grid, unsigned cells, uint8_t *key)
{
    if (!grid || !key || !cells) return ZOIB_EINVAL;
    unsigned run = 0;
    for (unsigned i = 0; i < 40; ++i) {
        run = grid->cells[i] ? 0 : run + 1;
        if (run == cells) {
            *key = i + 1 - cells;
            return ZOIB_OK;
        }
    }
    return ZOIB_EPLACEMENT;
}
