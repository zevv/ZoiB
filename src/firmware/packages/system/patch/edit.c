/*
 * Incremental 5.41 edits. Nothing here loads a patch or owns a DSP object
 * after insertion. Only stock maintenance removes published objects.
 */

#include "live.h"
#include "zpackage.h"

ZOIB_ASSERT(ZPATCH_OPTIONS == ZOIA_NOPTS, patch_options);

/* The allocator can immediately reuse a freed instance, even at the same
 * location. Retire its identity at destruction, not on the next host scan. */
static struct identity {
    zinst_t *instance;
    word id;
} ids[ZPATCH_WORDS / 14] = { 0 };

static word used = 0;
static word serial = 0;

void patch_free(zinst_t *m);

ZHOOK_ENTRY(fw_inst_free, patch_free);

void patch_free(zinst_t *m)
{
    for (word i = 0; i < used; ++i) {
        if (ids[i].instance == m) {
            ids[i] = ids[--used];
            break;
        }
    }
    fw_inst_free_orig(m);
}

static word identity(zinst_t *m)
{
    for (word i = 0; i < used; ++i) {
        if (ids[i].instance == m) {
            return ids[i].id;
        }
    }
    if (used == sizeof ids / sizeof *ids || serial == ~0u) {
        return 0;
    }

    ids[used++] = (struct identity){ m, ++serial };
    return serial;
}


/* Module catalog */

static int ordinary(const zdesc_t *d)
{
    /* The sampler owns an additional edit session (callbacks +2c..+34)
     * and file selector. Never emulate that lifecycle as a plain option. */
    return d->nopts <= 8 && !d->cb[2] && !d->cb[3] && !d->cb[4] &&
           (!d->extra || d->extra[1] != 1) && fw_template_listed(d);
}

static uint16_t code(const zinst_t *m)
{
    /* Even an inert "unknown fn" instance retains its saved identity. */
    return m->desc->id == ZMOD_VENDOR_ID ? ZPATCH_CUSTOM | m->opt[ZMOD_ID_BYTE] : m->desc->id;
}

zoib_result patch_types(zpatch_catalog visit, void *ctx, uint32_t *generation)
{
    if (!visit || !generation) {
        return ZOIB_EINVAL;
    }
    if (!patch_readable()) {
        return ZOIB_EBUSY;
    }
    if (!patch_zlookup || !patch_zlookup->generation) {
        return ZOIB_EIO;
    }

    /* The foreground visit is read-only, so all records share this epoch. */
    uint32_t epoch;
    zoib_result r = patch_zlookup->generation(&epoch);
    if (r != ZOIB_OK) {
        return r;
    }

    for (word i = 0; i < PATCH_STOCK_COUNT + ZPATCH_CUSTOM; ++i) {
        const struct zmod *custom = 0;
        const zdesc_t *d;

        if (i < PATCH_STOCK_COUNT) {
            d = fw_template_by_index(i);
            if (!d || d->id == ZMOD_VENDOR_ID || !ordinary(d)) {
                continue;
            }
        } else {
            r = patch_lookup(i - PATCH_STOCK_COUNT, &custom);
            if (r == ZOIB_ENOENT) {
                continue;
            }
            if (r != ZOIB_OK) {
                return r;
            }
            d = &custom->vdesc;
        }

        struct zpatch_type type = {
            .code = custom ? ZPATCH_CUSTOM | custom->fid : d->id,
            .count = d->nopts,
            .name = d->name,
        };

        for (word j = 0; j < d->nopts; ++j) {
            type.options[j].name = d->opt_name(j);
            type.options[j].count = d->opt_count(j);
            if (custom) {
                type.options[j].choices = custom->opts[j].values;
            }
        }

        r = visit(&type, ctx);
        if (r != ZOIB_OK) {
            return r;
        }
    }

    *generation = epoch;
    return ZOIB_OK;
}


/* Graph traversal and revision */

/* Revision covers slot, visible module metadata and directed endpoints.
 * OBSERVE hashes base settings separately. Never include advancing DSP state. */
static word mix(word h, const void *bytes, word n)
{
    const uint8_t *p = bytes;

    while (n--) {
        h = (h ^ *p++) * 16777619u;
    }

    return h;
}

static zoib_result scan(const struct zpatch_visitor *v, void *ctx, word *revision, word *words,
                        struct zpatch_observation *obs)
{
    if (!patch_readable()) {
        return ZOIB_EBUSY;
    }

    word h = 2166136261u ^ fw_current_slot();
    zjack_t *focus = 0;
    if (obs) {
        obs->values = 2166136261u;
        obs->slot = fw_current_slot();
        obs->page = fw_ui_page();
        obs->selected = fw_screen_turn == fw_jack_turn;
        if (obs->selected) {
            focus = fw_selected_jack;
            if (!focus) {
                return ZOIB_EBUSY;
            }
        }
    }

    if (words) {
        *words = 9 + 4 * fw_page_count() + fw_star_count();
    }

    for (zlist_t *n = fw_modules(); n; n = n->next) {
        zinst_t *m = n->item;
        struct zpatch_node node = {
            .id = identity(m),
            .code = code(m),
            .page = m->page,
            .key = m->key,
            .color = m->color,
            .name = m->name && *m->name ? m->name : m->desc->name,
        };
        if (!node.id) {
            return ZOIB_ELIMIT;
        }
        if (words) {
            *words += patch_module_words(m);
        }

        memcpy(node.options, m->opt, sizeof node.options);
        const uint8_t fields[] = { (uint8_t)node.code, (uint8_t)(node.code >> 8),
                                   node.page, node.key, node.color };
        h = mix(h, &node.id, sizeof node.id);
        h = mix(h, fields, sizeof fields);
        h = mix(h, node.options, sizeof node.options);
        word length = 0;
        while (length < 31 && node.name && node.name[length]) {
            ++length;
        }
        h = mix(h, node.name, length);
        if (!v && !obs) {
            continue;
        }

        zoib_result r = v ? v->node(&node, ctx) : ZOIB_OK;

        if (r != ZOIB_OK) {
            return r;
        }

        for (zlist_t *j = m->jacks; j; j = j->next) {
            zjack_t *item = j->item;

            if (!item) {
                continue;
            }

            if (obs && item->dir == ZJACK_IN && item->type == ZJACK_CV) {
                obs->values = mix(obs->values, &item->knob, sizeof item->knob);
            }
            if (!v && item != focus) {
                continue;
            }

            struct zpatch_port port;
            if (!patch_port(item, &port)) {
                return ZOIB_ECAPTURE;
            }

            if (item == focus) {
                obs->focus = port;
                focus = 0;
            }
            if (!v) {
                continue;
            }
            r = v->jack(port.jack, item->dir, item->type, item->name, ctx);
            if (r != ZOIB_OK) {
                return r;
            }
        }
    }

    if (focus) {
        return ZOIB_EBUSY;
    }

    zoib_result r = ZOIB_OK;
    zlist_t *wires = fw_connections();

    for (zlist_t *n = wires; n; n = n->next) {
        cable *c = n->item;
        struct zpatch_port a;
        struct zpatch_port b;

        if (!c->gain) {
            r = ZOIB_EBUSY; /* panel disconnect still ramping down */
            break;
        }

        if (!patch_port(c->source, &a) || !patch_port(c->target, &b)) {
            r = ZOIB_ECAPTURE;
            break;
        }

        if (words) {
            *words += 5;
        }

        const uint8_t ports[] = { a.page, a.key, a.jack, b.page, b.key, b.jack };
        h = mix(h, ports, sizeof ports);
        if (obs) {
            obs->values = mix(obs->values, &c->strength, sizeof c->strength);
        }
        if (v && (r = v->wire(a, b, c->strength, ctx)) != ZOIB_OK) {
            break;
        }
    }

    fw_free_nodes(&wires);
    if (r == ZOIB_OK) {
        *revision = h ? h : 1;
    }
    return r;
}

zoib_result patch_graph(const struct zpatch_visitor *v, void *ctx, word *revision)
{
    if (!revision || (v && (!v->node || !v->jack || !v->wire))) {
        return ZOIB_EINVAL;
    }
    return scan(v, ctx, revision, 0, 0);
}

zoib_result patch_observe(struct zpatch_observation *obs)
{
    if (!obs) {
        return ZOIB_EINVAL;
    }
    zoib_result r = scan(0, 0, &obs->revision, 0, obs);
    if (r == ZOIB_OK) {
        /* Never call the stock read-and-clear peak getter (0x2c6b4). */
        obs->meter = fw_dsp_meter;
        obs->block_cycles = fw_dsp_cycles;
    }
    return r;
}


/* Placement and jack compatibility */

/* Like the grid refresh at 81aca: enabled jacks are packed contiguously,
 * skipping null slots. Do not let the panel clip or hide another module. */
static word width(const zinst_t *m)
{
    word count = 0;

    for (zlist_t *n = m->jacks; n; n = n->next) {
        zjack_t *j = n->item;

        if (j && j->u04) {
            ++count;
        }
    }

    return count ? count : 1;
}

static int fits(const zinst_t *ignore, struct zpatch_port dest, word cells)
{
    if (dest.page >= 64 || dest.key + cells > 40) {
        return 0;
    }

    for (zlist_t *n = fw_modules(); n; n = n->next) {
        zinst_t *m = n->item;

        if (m != ignore && m->page == dest.page && m->key < dest.key + cells &&
            dest.key < m->key + width(m)) {
            return 0;
        }
    }

    return 1;
}

static zoib_result compatible(zinst_t *old, zinst_t *preview)
{
    /* The vendor merge preserves live jacks by list position, not grid key. */
    zlist_t *a = old->jacks;
    zlist_t *b = preview->jacks;
    int removed = 0;

    for (; a && b; a = a->next, b = b->next) {
        zjack_t *before = a->item;
        zjack_t *after = b->item;

        if (!before) {
            continue;
        }

        if (after) {
            if (before->type != after->type || before->dir != after->dir) {
                return ZOIB_ENOTSUP;
            }

            continue;
        }

        removed = 1;
    }

    if (a || b) {
        return ZOIB_ENOTSUP;
    }
    if (!removed) {
        return ZOIB_OK;
    }

    zlist_t *wires = fw_connections();
    zoib_result r = ZOIB_OK;

    for (a = old->jacks, b = preview->jacks; a && !r; a = a->next, b = b->next) {
        if (!a->item || b->item) {
            continue;
        }

        for (zlist_t *n = wires; n; n = n->next) {
            cable *c = n->item;

            if (c->source == a->item || c->target == a->item) {
                r = ZOIB_ECONNECTED;
                break;
            }
        }
    }

    fw_free_nodes(&wires);
    return r;
}


/* Apply a module preview */

/* Equivalent to 40a7c on a fresh preview, except the vendor writes an
 * owner pointer through NULL for every absent jack. Publish options and
 * jacks together; do all allocation and destruction outside the mask. */
static void merge(zinst_t *old, zinst_t *preview)
{
    word mask;

    __asm__ volatile("cli %0;" : "=d"(mask) : : "memory");
    memcpy(old->opt, preview->opt, sizeof old->opt);
    old->color = preview->color;

    zlist_t *a = old->jacks;
    zlist_t *b = preview->jacks;

    for (; a; a = a->next, b = b->next) {
        zjack_t *before = a->item;
        zjack_t *after = b->item;

        if (before && after) {
            before->name = after->name;
        } else {
            if (after) {
                after->inst = old;
            }

            a->item = after;
            b->item = before;
        }
    }

    __asm__ volatile("sti %0;" : : "d"(mask) : "memory");

    /* Removed jacks still belong to old. Use stock deletion to retire their
     * stars and panel references. The preview owns only its remaining jacks. */
    for (b = preview->jacks; b; b = b->next) {
        zjack_t *j = b->item;

        if (j && j->inst == old) {
            fw_jack_delete(j);
            b->item = 0;
        }
    }
}

static zoib_result configure(const struct zpatch_edit *e, zinst_t *old, word words)
{
    uint16_t type = old ? code(old) : e->code;
    const struct zmod *custom = 0;
    const zdesc_t *d;

    if (type >= ZPATCH_CUSTOM) {
        zoib_result r = patch_lookup(type - ZPATCH_CUSTOM, &custom);
        if (r != ZOIB_OK) {
            return r == ZOIB_ENOENT ? ZOIB_EMODULE : r;
        }
        d = &custom->vdesc;
    } else {
        d = type < PATCH_STOCK_COUNT ? fw_template_by_id(type) : 0;
    }

    if (!d || (!custom && d->id != type) || (old && old->desc != d)) {
        return ZOIB_EMODULE;
    }
    if (!ordinary(d)) {
        return ZOIB_ENOTSUP;
    }
    if (e->mask >> d->nopts || (old && !e->mask)) {
        return ZOIB_EOPTIONS;
    }

    uint8_t opts[ZOIA_NOPTS] = { 0 };

    if (old) {
        memcpy(opts, old->opt, sizeof opts);
        words -= patch_module_words(old);
    } else if (custom) {
        for (word i = 0; i < d->nopts; ++i) {
            opts[i] = custom->opts[i].def;
        }

        opts[ZMOD_ID_BYTE] = (uint8_t)custom->fid;
    } else if (d->defaults) {
        memcpy(opts, d->defaults, sizeof opts);
    }

    for (word i = 0; i < d->nopts; ++i) {
        if (!(e->mask & (1u << i))) {
            continue;
        }
        if (e->options[i] >= d->opt_count(i)) {
            return ZOIB_EOPTIONS;
        }

        opts[i] = e->options[i];
    }

    /* The 5.41 sequencer codec narrows the step count to a byte at
     * 5f840. Never create a configuration that would lose steps on SAVE. */
    if (d->id == 4 && (opts[0] + 1) * (opts[1] + 1) > 255) {
        return ZOIB_EOPTIONS;
    }
    if (!fits(old, e->first, 1)) {
        return ZOIB_EPLACEMENT;
    }

    unsigned color = e->color ? e->color : old ? old->color : fw_ui_color_get();
    zinst_t *m = fw_inst_new(d, opts, e->first.page, color, e->first.key, old ? old->flag : d->flag);
    if (!m) {
        return ZOIB_EEDIT;
    }

    zoib_result r = ZOIB_OK;

    if (!fits(old, e->first, width(m))) {
        r = ZOIB_EPLACEMENT;
    } else if (words + patch_module_words(m) >= ZPATCH_WORDS) {
        r = ZOIB_ELIMIT;
    } else if (old) {
        r = compatible(old, m);
    }
    if (r != ZOIB_OK || old) {
        if (r == ZOIB_OK) {
            merge(old, m);
        }

        fw_inst_free(m);
        return r;
    }

    fw_insert_module(m);
    if (fw_find_module(e->first.page, e->first.key) != m) {
        fw_inst_free(m);
        return ZOIB_EEDIT;
    }

    return ZOIB_OK;
}

/* Keep locations only across ticks. Never retain a jack or cable pointer
 * after requesting removal. The foreground owns one pending job. */
static struct zpatch_edit draining = { 0 };


/* Deferred edits */

zoib_result patch_drain(int *pending)
{
    if (!pending) {
        return ZOIB_EINVAL;
    }
    if (fw_graph_busy()) {
        *pending = 1;
    } else if (draining.op == ZPATCH_DELETE) {
        if (fw_find_module(draining.first.page, draining.first.key)) {
            return ZOIB_EEDIT;
        }
        *pending = 0;
    } else {
        zjack_t *a = patch_resolve(draining.first);
        zjack_t *b = patch_resolve(draining.second);
        *pending = a && b && fw_find_wire(a, b);
    }
    return ZOIB_OK;
}

zoib_result patch_mutate(const struct zpatch_edit *e, int *pending)
{
    if (!e || !pending) {
        return ZOIB_EINVAL;
    }

    int wire_edit = e->op == ZPATCH_CONNECT || e->op == ZPATCH_DISCONNECT;

    if ((unsigned)e->op > ZPATCH_DISCONNECT ||
        (!wire_edit && (e->first.jack || e->second.jack)) ||
        (!wire_edit && e->op != ZPATCH_MOVE && (e->second.page || e->second.key)) ||
        (e->op != ZPATCH_INSERT && e->code) ||
        (e->op != ZPATCH_INSERT && e->op != ZPATCH_CONFIGURE && (e->mask || e->color))) {
        return ZOIB_ENOTSUP;
    }

    if (e->code >= ZPATCH_TYPE_LIMIT || e->color > 15 || e->strength > 11200 ||
        (e->op != ZPATCH_CONNECT && e->strength)) {
        return ZOIB_EINVAL;
    }

    word revision;
    word words;
    zoib_result r = scan(0, 0, &revision, &words, 0);

    if (r != ZOIB_OK) {
        return r;
    }
    if (revision != e->revision) {
        return ZOIB_EREVISION;
    }

    if (wire_edit) {
        zjack_t *a = patch_resolve(e->first);
        zjack_t *b = patch_resolve(e->second);

        if (!a || !b || a->dir != ZJACK_OUT || b->dir != ZJACK_IN || a->type != b->type) {
            return ZOIB_EWIRING;
        }

        cable *wire = fw_find_wire(a, b);

        if (e->op == ZPATCH_CONNECT) {
            if (wire) {
                return ZOIB_EEXIST;
            }
            if (words + 5 >= ZPATCH_WORDS) {
                return ZOIB_ELIMIT;
            }

            /* Stock 0x2cb56, but set the requested target before publishing.
             * The setter skips equal values; even raw zero needs conversion. */
            wire = fw_wire_new(a, b);
            if (!wire) {
                return ZOIB_EEDIT;
            }
            wire->strength = ~0u;
            fw_set_strength(wire, e->strength);
            if (!wire->gain) {
                fw_free(wire);
                return ZOIB_EEDIT;
            }
            fw_insert_wire(wire);
            *pending = 0;
            return ZOIB_OK;
        }

        if (!wire) {
            return ZOIB_ENOENT;
        }

        draining = *e;
        fw_disconnect(wire);
        *pending = 1;
        return ZOIB_OK;
    }

    if (e->first.page >= 64 || e->first.key >= 40) {
        return ZOIB_EPLACEMENT;
    }

    zinst_t *m = fw_find_module(e->first.page, e->first.key);

    if (e->op != ZPATCH_INSERT && !m) {
        return ZOIB_ENOENT;
    }

    switch (e->op) {
    case ZPATCH_INSERT:
        r = m ? ZOIB_EPLACEMENT : configure(e, 0, words);
        break;
    case ZPATCH_MOVE:
        if (!fits(m, e->second, width(m))) {
            return ZOIB_EPLACEMENT;
        }

        fw_move_module(m, e->second.key, e->second.page);
        break;
    case ZPATCH_DELETE:
        draining = *e;
        fw_remove_module(m);
        *pending = 1;
        return ZOIB_OK;
    case ZPATCH_CONFIGURE:
        if (e->color && !e->mask) {
            m->color = e->color;
        } else {
            r = configure(e, m, words);
        }
        break;
    default:
        return ZOIB_ENOTSUP;
    }
    if (r == ZOIB_OK) {
        *pending = 0;
    }
    return r;
}
