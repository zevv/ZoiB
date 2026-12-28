/*
 * 5.41 live graph. No MIDI, flash, SD, stored-patch or stock load calls.
 * Like panel LOAD this expects trusted vendor patches: stock callbacks own
 * their private data, and the stock allocator is not failure-safe.
 */

#include "live.h"
#include "zpackage.h"

ZOIB_QUALITY(ZOIB_BAD);

const struct zoib_ZLOOKUP_v3 *patch_zlookup ZOIB_IMPORTS;

static word previous[ZPATCH_WORDS] = { 0 };

static struct {
    word slot;
    word guard;
    word *incoming; /* caller borrow, only during a pending replace */
    zoib_result status;
    int pending;
    int armed;
    int cleared;
} job = { 0 };

/* The shortest record is 10 header words and a 16-byte name. Keep the
 * validation index off the stack without retaining pointers to the image. */
static word records[ZPATCH_WORDS / 14] = { 0 };


/* Module records */

static zoib_result saved_custom(const word *record, const struct zmod **out)
{
    const uint8_t *opts = (const uint8_t *)(record + 8);
    zoib_result r = patch_lookup(opts[ZMOD_ID_BYTE], out);
    return r == ZOIB_ENOENT ? ZOIB_EMODULE : r;
}

/* Private field widths from the 5.41 serialization callbacks. The sequencer
 * has a fixed prefix, then two bytes per extra step per track (5f828).
 * It reads the prefix unconditionally, unlike the bounded 420dc helper. */
static word private_size(word id, const uint8_t *opts)
{
    switch (id) {
    case 14:
    case 15:
    case 16:
    case 21:
    case 28:
    case 44:
    case 45:
    case 58:
    case 73:
    case 97:
    case 98:
        return 1;
    case 10:
    case 13:
    case 59:
    case 77:
    case 86:
    case 88:
    case 89:
    case 90:
    case 91:
        return 4;
    case 5:
    case 29:
    case 41:
    case 43:
    case 49:
    case 69:
    case 70:
    case 71:
    case 75:
    case 84:
    case 85:
    case 107:
        return 8;
    case 83:
    case 106:
        return 12;
    case 6:
        return 28;
    case 104:
        return 32;
    case 76:
        return 64;
    case 37:
        return 168;
    case 102:
        return 524;
    case 4: {
        word steps = (opts[0] + 1) * (opts[1] + 1);
        return 572 + (steps > 32 ? 2 * (steps - 32) * (opts[2] + 1) : 0);
    }

    default:
        return 0;
    }
}

/* Private bytes of a sub-module instance: the registered module of its
 * function id. An unknown function gives 0; capture refuses it anyway. */
static word custom_size(const zinst_t *m)
{
    const struct zmod *custom;
    return patch_lookup(m->opt[ZMOD_ID_BYTE], &custom) == ZOIB_OK ? custom->private_size : 0;
}

/* Current SAVE sizes, without invoking any private serialization callbacks.
 * Includes the extended color word and counts only present CV inputs. */
word patch_module_words(const zinst_t *m)
{
    word bytes = m->desc->id == ZMOD_VENDOR_ID ? custom_size(m) : private_size(m->desc->id, m->opt);
    word words = 15 + (bytes + 3) / 4;

    for (zlist_t *n = m->jacks; n; n = n->next) {
        zjack_t *j = n->item;

        if (j && j->dir == ZJACK_IN && j->type == ZJACK_CV) {
            ++words;
        }
    }

    return words;
}

static zoib_result module_ok(const word *r)
{
    const uint8_t *opts = (const uint8_t *)(r + 8);

    if (r[1] == ZMOD_VENDOR_ID) {
        const struct zmod *m;
        zoib_result error = saved_custom(r, &m);

        if (error != ZOIB_OK) {
            return error;
        }

        for (word i = 0; i < m->nopts; ++i) {
            if (opts[i] >= m->opts[i].nvalues) {
                return ZOIB_EOPTIONS;
            }
        }

        word knobs = 0;

        for (word i = 0; i < m->njacks; ++i) {
            const struct zmod_jackdef *j = m->jacks + i;

            if (j->dir == ZJACK_IN && j->type == ZJACK_CV && ZMOD_JACK_ON(j, opts)) {
                ++knobs;
            }
        }

        if (knobs != r[6] || r[7] != m->private_size || r[3] == 127) {
            return ZOIB_EOPTIONS;
        }
    } else {
        const zdesc_t *d = r[1] < PATCH_STOCK_COUNT ? fw_template_by_id(r[1]) : 0;

        if (!d || d->id != r[1]) {
            return ZOIB_EMODULE;
        }
        if ((r[3] == 127) != (d->extra && d->extra[1] == 1) || r[2] > d->flag) {
            return ZOIB_EBADMSG;
        }

        /* Callbacks take menu indices, not file indices (sequencer, sampler). */
        uint8_t menu[ZOIA_NOPTS];

        fw_decode_opts(opts, menu, d);

        for (word i = 0; i < d->nopts; ++i) {
            /* Sampler's file selector (option 0) reports zero choices.
             * Its path is in private data; the option byte must be zero. */
            int choices = d->opt_count ? d->opt_count(i) : 0;

            if (menu[i] >= choices && !(r[1] == 102 && !i && !menu[i])) {
                return ZOIB_EOPTIONS;
            }
        }

        /* Legacy reverse delay: 8 bytes; 6b4e0 now writes 12. Legacy
         * sequencers use a fixed extension, selected by the marker. */
        word size = private_size(r[1], menu);

        if (r[1] == 4 && r[7] >= 572 && ((const uint8_t *)(r + 10 + r[6]))[513] != 1) {
            size = 4156;
        }
        if (r[7] != size && !(r[1] == 106 && r[7] == 8)) {
            return ZOIB_EBADMSG;
        }
    }

    return ZOIB_OK;
}


/* Image validation */

static zoib_result endpoint(const word *r, word jack, unsigned dir)
{
    if (jack >= 128) {
        return ZOIB_EWIRING;
    }
    if (r[1] != ZMOD_VENDOR_ID) {
        return ZOIB_OK; /* stock optional jacks resolve only after construction */
    }

    const struct zmod *m;
    zoib_result error = saved_custom(r, &m);
    if (error != ZOIB_OK) {
        return error;
    }

    const uint8_t *opts = (const uint8_t *)(r + 8);
    return jack < m->njacks && m->jacks[jack].dir == dir && ZMOD_JACK_ON(&m->jacks[jack], opts)
               ? ZOIB_OK : ZOIB_EWIRING;
}

static zoib_result validate(const word *image, word size)
{
    if (size < ZPATCH_MIN || size >= ZPATCH_WORDS || image[0] != size) {
        return ZOIB_ELIMIT;
    }

    const word *p = image + 6;
    const word *end = image + size;
    word n = image[5];

    if (n > ZPATCH_WORDS / 14 || ((const uint8_t *)image)[19]) {
        return ZOIB_EBADMSG;
    }

    for (word i = 0; i < n; ++i) {
        if (end - p < 14 || *p > (word)(end - p) || p[6] > 128 || p[7] > size * 4 ||
            *p != 14 + p[6] + (p[7] + 3) / 4 || (p[3] >= 64 && p[3] != 127) || p[4] > 15 ||
            p[5] >= (p[3] == 127 ? 44u : 40u) || ((const uint8_t *)(p + *p))[-1]) {
            return ZOIB_EBADMSG;
        }

        for (word k = 0; k < p[6]; ++k) {
            if (p[10 + k] > 65535) {
                return ZOIB_EBADMSG;
            }
        }

        for (word j = 0; j < i; ++j) {
            const word *prior = image + records[j];
            if (prior[3] == p[3] && prior[5] == p[5]) {
                return ZOIB_EBADMSG;
            }
        }

        zoib_result error = module_ok(p);
        if (error != ZOIB_OK) {
            return error;
        }

        records[i] = p - image;
        p += *p;
    }

    if (p == end || *p >= ZPATCH_WORDS || *p * 5 >= (word)(end - p)) {
        return ZOIB_EBADMSG;
    }

    word count = *p++;
    const word *wires = p;

    for (word i = 0; i < count; ++i, p += 5) {
        if (p[0] >= n || p[2] >= n) {
            return ZOIB_EWIRING;
        }
        zoib_result error = endpoint(image + records[p[0]], p[1], ZJACK_OUT);
        if (error == ZOIB_OK) {
            error = endpoint(image + records[p[2]], p[3], ZJACK_IN);
        }
        if (error != ZOIB_OK) {
            return error;
        }

        for (const word *w = wires; w < p; w += 5) {
            if (p[0] == w[0] && p[1] == w[1] && p[2] == w[2] && p[3] == w[3]) {
                return ZOIB_EWIRING;
            }
        }
    }

    if (p == end || *p > 64 || *p * 4 >= (word)(end - p)) {
        return ZOIB_EBADMSG;
    }

    word pages = *p++;

    for (word i = 0; i < pages; ++i, p += 4) {
        if (((const uint8_t *)p)[15]) {
            return ZOIB_EBADMSG;
        }
    }
    if (p == end) {
        return ZOIB_OK; /* legacy: no stars or extended colors */
    }
    word stars = *p++;

    if (stars > (word)(end - p)) {
        return ZOIB_EBADMSG;
    }

    for (word i = 0; i < stars; ++i, ++p) {
        word s = *p;

        if ((s >> 31) ? ((-s & 255) - 1 >= count) : ((s & 65535) >= n)) {
            return ZOIB_EWIRING;
        }
    }

    if (p != end && (word)(end - p) != n) {
        return ZOIB_EBADMSG;
    }

    while (p < end) {
        if (*p++ > 15) {
            return ZOIB_EBADMSG;
        }
    }

    return ZOIB_OK;
}


/* Capture the live graph */

int patch_readable(void)
{
    return !job.pending && !fw_load_state && !fw_graph_busy() &&
           !fw_sort_index && !fw_ui_blocked();
}

static void copy_name(word *dst, const char *src)
{
    for (word i = 0; i < 15 && src[i]; ++i) {
        ((char *)dst)[i] = src[i];
    }
}

static zoib_result capture(word *image)
{
    if (!image) {
        return ZOIB_EINVAL;
    }
    /* Whole-patch transfers still require the grid. */
    if (!patch_readable() || fw_ui_handlers[0] != (void (*)(void))fw_ui_key_press ||
        fw_screen_turn == fw_jack_turn) {
        return ZOIB_EBUSY;
    }

    zoib_result error = ZOIB_ECAPTURE;
    zlist_t *mods = fw_sorted(fw_modules(), fw_module_before);
    zlist_t *all = fw_connections();

    fw_sort_index = mods; /* comparator 7c7f0 needs the canonical module order */
    zlist_t *wires = fw_sorted(all, fw_connection_before);

    fw_sort_index = 0;

    int complete = fw_list_count(mods) == fw_list_count(fw_modules()) &&
                   fw_list_count(wires) == fw_list_count(all);

    fw_free_nodes(&all);
    if (!complete) {
        goto done;
    }

    memset(image, 0, ZPATCH_WORDS * 4);
    copy_name(image + 1, fw_patch_name(fw_current_slot(), 1));
    image[5] = fw_list_count(mods);

    word *p = image + 6;
    word *end = image + ZPATCH_WORDS;
    word pages = fw_page_count();
    word stars = fw_star_count();
    word cables = 1 + 5 * fw_list_count(wires);
    word tail = cables + 1 + 4 * pages + 1 + stars + image[5];

    if (tail >= (word)(end - p)) {
        goto done;
    }

    for (zlist_t *n = mods; n; n = n->next) {
        zinst_t *m = n->item;
        uint8_t color = m->color;

        fw_legacy_color(m);

        word length = fw_encode_module(m, p, end - p);

        m->color = color;
        if (!length || length + tail >= (word)(end - p)) {
            goto done;
        }

        /* The stock serializer copies rounded words. Never transmit stale
         * heap padding, or include it in the optimistic edit guard. */
        if (p[7] & 3) {
            memset((uint8_t *)(p + 10 + p[6]) + p[7], 0, -p[7] & 3);
        }

        p += length;
    }

    if (fw_encode_wires(p, wires, mods) != cables) {
        goto done;
    }

    p += cables;
    *p++ = pages;

    for (word i = 0; i < pages; ++i, p += 4) {
        copy_name(p, fw_page_name(i));
    }

    if (fw_encode_stars(p, mods, wires) != stars + 1) {
        goto done;
    }

    p += stars + 1;

    for (zlist_t *n = mods; n; n = n->next) {
        *p++ = ((zinst_t *)n->item)->color;
    }

    image[0] = p - image;
    error = validate(image, image[0]);

done:
    fw_free_nodes(&mods);
    fw_free_nodes(&wires);
    return error;
}


/* Rebuild the graph */

static zjack_t *module_jack(zinst_t *m, word file_jack)
{
    int i = fw_jack_index(m->desc, file_jack);
    zlist_t *j = m->jacks;

    while (j && i > 0) {
        --i;
        j = j->next;
    }

    return i == 0 && j ? j->item : 0;
}

static zjack_t *jack(zlist_t *mods, word index, word file_jack)
{
    while (mods && index--) {
        mods = mods->next;
    }

    return mods ? module_jack(mods->item, file_jack) : 0;
}

/* All fallible construction precedes publication. The two temporary lists
 * own their items until the graph takes them. */
static zoib_result build(word *image)
{
    zlist_t *mods = 0;
    zlist_t *wires = 0;
    word *p = image + 6;
    word *end = image + image[0];

    for (word i = 0; i < image[5]; ++i) {
        zinst_t *m = 0;
        uint8_t ok = 0;
        word length = fw_patch_load_module(&m, p, &ok);

        if (!m) {
            goto fail;
        }

        if (!fw_list_append(&mods, m)) {
            fw_inst_free(m);
            goto fail;
        }

        if (!ok || length != *p || m->page != p[3] || m->key != p[5]) {
            goto fail;
        }

        word knobs = 0;

        for (zlist_t *j = m->jacks; j; j = j->next) {
            zjack_t *in = j->item;

            if (in && in->dir == ZJACK_IN && in->type == ZJACK_CV) {
                ++knobs;
            }
        }

        if (knobs != p[6]) {
            goto fail;
        }

        p += length;
    }

    word count = *p++;

    for (word i = 0; i < count; ++i, p += 5) {
        zjack_t *a = jack(mods, p[0], p[1]);
        zjack_t *b = jack(mods, p[2], p[3]);

        if (!a || !b || a->dir != ZJACK_OUT || b->dir != ZJACK_IN || a->type != b->type) {
            goto fail;
        }

        void *wire = 0;

        if (fw_decode_wire(&wire, p, mods) != 5 || !wire) {
            goto fail;
        }

        if (!fw_list_append(&wires, wire)) {
            fw_free(wire);
            goto fail;
        }
    }

    word pages = *p++;
    word *stars = p + pages * 4;

    if (stars < end) {
        for (word i = 1; i <= *stars; ++i) {
            word s = stars[i];

            if (!(s >> 31)) {
                /* Stars use the live list index, not the cable index map. */
                const zlist_t *n = mods;

                for (word k = s & 65535; k; --k) {
                    n = n->next;
                }

                n = ((zinst_t *)n->item)->jacks;

                for (word k = (s >> 16) & 127; n && k; --k) {
                    n = n->next;
                }

                if (!n || !n->item) {
                    goto fail;
                }
            }
        }
    }

    for (word i = 0; i < pages; ++i, p += 4) {
        fw_set_page_name(i, (const char *)p);
    }

    if (p < end) {
        p += fw_decode_stars(p, mods, wires);
    }

    for (zlist_t *n = mods; n; n = n->next) {
        zinst_t *m = n->item;

        if (p < end) {
            m->color = *p++;
        }

        fw_insert_module(m);
    }

    for (zlist_t *n = wires; n; n = n->next) {
        cable *c = n->item;

        if (c->target->type == ZJACK_CV) {
            c->current = c->gain; /* stock 7d368: only audio ramps */
        }
        fw_insert_wire(c);
    }

    fw_free_nodes(&mods);
    fw_free_nodes(&wires);
    fw_patch_set_name(job.slot, 1, (const char *)(image + 1));
    return ZOIB_OK;

fail:
    for (zlist_t *n = wires; n; n = n->next) {
        fw_free(n->item);
    }

    for (zlist_t *n = mods; n; n = n->next) {
        fw_inst_free(n->item);
    }

    fw_free_nodes(&mods);
    fw_free_nodes(&wires);
    return ZOIB_EEDIT;
}


/* Schedule changes at a graph tick */

/* Guard the editable graph, not playback. The LFO, for example, serializes
 * eight changing bytes even with the panel untouched. Keep private bytes
 * intact in the snapshot used for recovery and file transfer. */
static word fingerprint(void)
{
    const word *start = previous;
    const word *p = previous + 6;
    word sum = 1;

    for (word i = 0; i < previous[5]; ++i) {
        if (p[7]) {
            const word *data = p + 10 + p[6];

            sum = mz_adler32(sum, (const uint8_t *)start, 4 * (data - start));
            start = data + (p[7] + 3) / 4;
        }

        p += *p;
    }

    return mz_adler32(sum, (const uint8_t *)start, 4 * (previous + previous[0] - start));
}

static zoib_result status(int *pending)
{
    if (!pending) {
        return ZOIB_EINVAL;
    }
    if (job.status != ZOIB_OK) {
        return job.status;
    }
    *pending = job.pending;
    return ZOIB_OK;
}

static zoib_result begin(void)
{
    zoib_result r = capture(previous);
    if (r == ZOIB_EBUSY) {
        return r;
    }
    job.armed = r == ZOIB_OK;
    if (r != ZOIB_OK) {
        return r;
    }

    job.slot = fw_current_slot();
    job.guard = fingerprint();
    return ZOIB_OK;
}

static void cleared(void)
{
    if (job.incoming) {
        job.cleared = 1;
    }
}

static zoib_result replace(word *image, word words, int *pending)
{
    if (!image || !pending) {
        return ZOIB_EINVAL;
    }
    if (!job.armed || job.pending) {
        return ZOIB_EBUSY;
    }

    zoib_result r = validate(image, words);
    if (r == ZOIB_OK) {
        r = capture(previous);
    }
    if (r == ZOIB_EBUSY) {
        return r;
    }
    job.armed = 0;
    if (r != ZOIB_OK) {
        return r;
    }
    if (fw_current_slot() != job.slot || fingerprint() != job.guard) {
        return ZOIB_ESTALE;
    }

    job.incoming = image;
    job.cleared = 0;
    job.status = ZOIB_OK;
    job.pending = 1;
    fw_screen_set(0, 0, 0, 0, 0, 0); /* stock loading screen */
    fw_clear_graph(cleared);
    return status(pending);
}

/* List cursors don't borrow graph objects. A selected jack also survives
 * an insertion or connection. Otherwise refresh the grid after the edit. */
static int keep_screen(const struct zpatch_edit *change)
{
    if (fw_screen_turn == fw_jack_turn) {
        return change->op == ZPATCH_INSERT || change->op == ZPATCH_CONNECT;
    }
    return fw_screen_turn == fw_patch_list_turn || fw_screen_turn == fw_page_list_turn;
}

static zoib_result edit(const struct zpatch_edit *change, int *pending)
{
    if (!change || !pending) {
        return ZOIB_EINVAL;
    }
    /* The stock option editor retains live jacks for BACK until Done or
     * cancel. Do not invalidate that snapshot. Merely browsing is fine.
     * patch_mutate's scan checks graph stability and revision. */
    if (fw_edit_active()) {
        return ZOIB_EBUSY;
    }

    int next;
    zoib_result r = patch_mutate(change, &next);
    if (r != ZOIB_OK) {
        return r;
    }

    job.armed = 0;
    job.slot = fw_current_slot();
    job.status = ZOIB_OK;
    job.pending = next;
    fw_clear_undo(); /* historical locations may no longer be valid */
    if (next) {
        /* Retire panel callbacks before a jack or cable can disappear. */
        fw_screen_set(0, 0, 0, 0, 0, 0);
    } else if (!keep_screen(change)) {
        fw_show_patch(job.slot, 0);
    }

    *pending = next;
    return ZOIB_OK;
}

static void finish(zoib_result terminal)
{
    job.incoming = 0;
    job.cleared = 0;
    job.status = terminal;
    job.pending = 0;
}

void patch_tick(void);

ZHOOK_ENTRY(fw_graph_tick, patch_tick);

void patch_tick(void)
{
    fw_graph_tick_orig();
    if (!job.pending) {
        return;
    }

    /* The vendor has a single teardown callback. A stock program change
     * supersedes the job; never publish into the newly selected slot. */
    if (fw_load_state || fw_current_slot() != job.slot) {
        finish(ZOIB_ESUPERSEDED);
        return;
    }

    if (!job.incoming) {
        int pending;
        zoib_result r = patch_drain(&pending);
        if (r != ZOIB_OK || !pending) {
            finish(r);
            fw_show_patch(job.slot, 0);
        }
        return;
    }

    if (!job.cleared) {
        return;
    }
    zoib_result r = build(job.incoming);
    if (r != ZOIB_OK) {
        r = build(previous) == ZOIB_OK ? ZOIB_ERESTORED : ZOIB_ELOST;
    }
    finish(r);
    fw_set_page(0);
    fw_show_patch(job.slot, 0);
}


/* Parameter access */

/* Resolve afresh on every command. File indices can differ from list order;
 * disabled optional jacks have a list node but no item. */
zjack_t *patch_resolve(struct zpatch_port port)
{
    zinst_t *m = fw_find_module(port.page, port.key);
    return m && port.jack < fw_list_count(m->jacks) ? module_jack(m, port.jack) : 0;
}

int patch_port(zjack_t *j, struct zpatch_port *port)
{
    zinst_t *m = j->inst;
    int index = fw_list_index(m->jacks, j);

    if (index < 0) {
        return 0;
    }

    int file = fw_file_jack(m->desc, index);

    if (file < 0 || file >= 128) {
        return 0;
    }

    *port = (struct zpatch_port){ m->page, m->key, file };
    return 1;
}

static int describe_port(zjack_t *j, struct zpatch_port *port, struct zpatch_label *name)
{
    zinst_t *m = j->inst;

    name->module = m->name && *m->name ? m->name : m->desc->name;
    name->jack = j->name;
    return patch_port(j, port);
}

static int knob(const zjack_t *j)
{
    return j && j->dir == ZJACK_IN && j->type == ZJACK_CV;
}

static zoib_result access_param(zjack_t *first, cable *wire, const struct zpatch_change *change,
                                struct zpatch_param *out)
{
    if (!describe_port(first, &out->address.first, &out->first) ||
        (wire && !describe_port(wire->target, &out->address.second, &out->second))) {
        return ZOIB_ECAPTURE;
    }

    out->address.cable = wire != 0;

    word value = wire ? wire->strength : first->knob;

    if (change) {
        word max = wire ? 11200 : 65535;

        if (change->value > max || (change->conditional && change->expected > max)) {
            return ZOIB_EINVAL;
        }
        if (change->conditional && change->expected != value) {
            return ZOIB_ECONFLICT;
        }
        if (wire) {
            fw_set_strength(wire, change->value); /* like the panel at 31494; leave the ramp alone */
        } else {
            first->knob = change->value;
        }

        value = change->value;
    }

    out->value = value;
    out->display[0] = 0;
    if (!wire && first->fmt) {
        first->fmt(first, (int32_t)(value << 16), out->display);
    }

    return ZOIB_OK;
}

static zoib_result check_revision(word expected)
{
    word revision;
    zoib_result r = patch_graph(0, 0, &revision);
    return r != ZOIB_OK ? r : revision == expected ? ZOIB_OK : ZOIB_EREVISION;
}

static zoib_result cv(struct zpatch_port port, word revision, struct zpatch_cv *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }
    zoib_result r = check_revision(revision);
    if (r != ZOIB_OK) {
        return r;
    }
    const volatile zjack_t *jack = patch_resolve(port);
    if (!jack || jack->type != ZJACK_CV) {
        return ZOIB_ENOENT;
    }
    out->input = jack->dir == ZJACK_IN;
    out->knob = out->input ? jack->knob : 0;
    out->signal = jack->cv;
    return ZOIB_OK;
}

static zoib_result param(const struct zpatch_address *address, const struct zpatch_change *change,
                         struct zpatch_param *out)
{
    if (!address || !out) {
        return ZOIB_EINVAL;
    }
    if (!patch_readable()) {
        return ZOIB_EBUSY;
    }
    if (change && change->revision) {
        zoib_result r = check_revision(change->revision);
        if (r != ZOIB_OK) {
            return r;
        }
    }

    zjack_t *a = patch_resolve(address->first);

    if (!address->cable) {
        return knob(a) ? access_param(a, 0, change, out) : ZOIB_ENOENT;
    }

    zjack_t *b = patch_resolve(address->second);

    if (!a || !b || a->dir != ZJACK_OUT || b->dir != ZJACK_IN || a->type != b->type) {
        return ZOIB_ENOENT;
    }

    cable *wire = fw_find_wire(a, b);

    /* Zero target gain means deletion in progress, not the -100 dB setting. */
    return wire && wire->gain ? access_param(a, wire, change, out) : ZOIB_ENOENT;
}

static zoib_result params(zpatch_visit visit, void *ctx)
{
    if (!visit) {
        return ZOIB_EINVAL;
    }
    if (!patch_readable()) {
        return ZOIB_EBUSY;
    }

    struct zpatch_param p;

    for (zlist_t *n = fw_modules(); n; n = n->next) {
        zinst_t *m = n->item;

        for (zlist_t *j = m->jacks; j; j = j->next) {
            if (!knob(j->item)) {
                continue;
            }

            zoib_result r = access_param(j->item, 0, 0, &p);
            if (r == ZOIB_OK) {
                r = visit(&p, ctx);
            }
            if (r != ZOIB_OK) {
                return r;
            }
        }
    }

    zoib_result r = ZOIB_OK;
    zlist_t *wires = fw_connections();

    for (zlist_t *n = wires; n; n = n->next) {
        cable *wire = n->item;

        if (!wire->gain) {
            continue;
        }

        r = access_param(wire->source, wire, 0, &p);
        if (r == ZOIB_OK) {
            r = visit(&p, ctx);
        }
        if (r != ZOIB_OK) {
            break;
        }
    }

    fw_free_nodes(&wires);
    return r;
}

/* Patch service interface */

struct zoib_PATCH_v9 zoib_exports ZOIB_EXPORTS = {
    .cv = cv,
    .observe = patch_observe,
    .capture = capture,
    .begin = begin,
    .replace = replace,
    .status = status,

    .params = params,
    .param = param,
    .types = patch_types,
    .graph = patch_graph,
    .edit = edit,
};

zoib_result zoib_init(const void *previous)
{
    return previous ? ZOIB_ENOTSUP : ZOIB_OK;
}
