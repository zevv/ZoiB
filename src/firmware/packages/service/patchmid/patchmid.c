/*
 * PATCHMID. One immutable download or staged upload. Fragmentation and
 * compression never expose the monitor, package or SD scratch buffers.
 */

#include "zmon.h"
#include "zpackage.h"
#include "zpatch.h"
#include "zmod_variant.h"
#include "ztransfer.h"
#include "wire/zbytes.h"
#include "wire/patchmid.h"

ZOIB_QUALITY(ZOIB_BAD);

ZOIB_ASSERT(ZPATCH_WORDS * 4 == ZPM_IMAGE_BYTES && ZPATCH_MIN * 4 == ZPM_MIN_BYTES, patch_limits);

ZOIB_ASSERT(2 + 6 + FRAGMENT <= ZL_MAX_PAYLOAD, patch_fragment_fits);
ZOIB_ASSERT(ZPATCH_INSERT == ZPM_INSERT &&
            ZPATCH_DELETE == ZPM_DELETE && ZPATCH_MOVE == ZPM_MOVE &&
            ZPATCH_CONFIGURE == ZPM_CONFIGURE && ZPATCH_CONNECT == ZPM_CONNECT &&
            ZPATCH_DISCONNECT == ZPM_DISCONNECT, patch_wire_operations);
ZOIB_ASSERT(ZPATCH_OPTIONS == ZPM_OPTIONS, patch_wire_options);

enum phase { IDLE, DOWNLOAD, UPLOAD, ACTIVATING };

struct {
    const struct zoib_MIDI_v2 *midi;
    const struct zoib_PATCH_v9 *graph;
} zpm_imports ZOIB_IMPORTS;

static struct {
    enum phase phase;
    uint32_t ticket;
    unsigned length;
    unsigned sum;
    unsigned received;
    unsigned buffered;
    unsigned next_type; /* ordinal of the next page, zero if none */
    uint32_t generation;
    unsigned image[ZPATCH_WORDS];
    uint8_t block[ZTRANSFER_CHUNK];
} s = { 0 };


/* A record is kind, u16 value, one or two port triples, then terminated
 * module/jack labels per port and (knobs only) the vendor display text. */
#define RECORD_MAX (3u + 6u + 4u * 16u)

ZOIB_ASSERT(RECORD_MAX <= ZL_MAX_PAYLOAD, patch_param_fits);
ZOIB_ASSERT(sizeof(struct zpatch_port) == 3, patch_port_size);

static uint8_t *text(uint8_t *p, const char *src)
{
    for (unsigned i = 0; i < 15 && src && src[i]; ++i) {
        *p++ = src[i];
    }

    *p++ = 0;
    return p;
}

static unsigned encode(uint8_t *dst, const struct zpatch_param *param)
{
    const struct zpatch_address *a = &param->address;

    dst[0] = a->cable;
    zput_le(dst + 1, param->value, 2);
    memcpy(dst + 3, &a->first, 3);

    uint8_t *p = dst + 6;

    if (a->cable) {
        memcpy(p, &a->second, 3);
        p += 3;
    }

    p = text(text(p, param->first.module), param->first.jack);
    p = a->cable ? text(text(p, param->second.module), param->second.jack)
                 : text(p, param->display);

    return p - dst;
}

static zoib_result collect(const struct zpatch_param *param, void *ctx)
{
    if (sizeof s.image - s.length < RECORD_MAX) {
        return ZOIB_ELIMIT;
    }

    s.length += encode((uint8_t *)ctx + s.length, param);
    return ZOIB_OK;
}


/* Graph and catalog snapshots */

/* Graph and catalog share the bounded snapshot buffer and block protocol.
 * Records are independent of the .bin layout and never contain pointers. */
static uint8_t *reserve(unsigned n)
{
    if (n > sizeof s.image - s.length) {
        return 0;
    }

    uint8_t *p = (uint8_t *)s.image + s.length;

    s.length += n;
    return p;
}

static int label(const char *src)
{
    unsigned n = 0;

    /* Wire labels have a fixed 31-byte limit, independent of page space. */
    while (n < 31 && src && src[n]) {
        ++n;
    }

    uint8_t *dst = reserve(n + 1);

    if (!dst) {
        return 0;
    }
    if (n) {
        memcpy(dst, src, n);
    }

    dst[n] = 0;
    return 1;
}

static zoib_result type_record(const struct zpatch_type *t)
{
    if (t->code >= ZPATCH_TYPE_LIMIT || t->code == ZMOD_VENDOR_ID) {
        return ZOIB_EMODULE;
    }
    if (t->count > sizeof t->options / sizeof t->options[0]) {
        return ZOIB_EOPTIONS;
    }
    uint8_t *p = reserve(ZPM_TYPE_SIZE);

    if (!p || !label(t->name)) {
        return ZOIB_ELIMIT;
    }

    zput_le(p, t->code, 2);
    p[2] = t->count;

    int named = t->code >= ZPATCH_CUSTOM;
    for (unsigned i = 0; i < t->count; ++i) {
        const struct zpatch_option *o = &t->options[i];

        if (o->count > (named ? 16u : 256u) || (named && o->count && !o->choices)) {
            return ZOIB_EOPTIONS;
        }
        p = reserve(2);
        if (!p || !label(o->name)) {
            return ZOIB_ELIMIT;
        }

        zput_le(p, o->count, 2);
        if (named) {
            for (unsigned j = 0; j < o->count; ++j) {
                if (!label(o->choices[j])) {
                    return ZOIB_ELIMIT;
                }
            }
        }
    }

    return ZOIB_OK;
}

static zoib_result node_record(const struct zpatch_node *m, void *ctx)
{
    (void)ctx;

    if (m->code >= ZPATCH_TYPE_LIMIT || m->code == ZMOD_VENDOR_ID) {
        return ZOIB_EMODULE;
    }
    uint8_t *p = reserve(ZPM_NODE_SIZE);

    if (!p || !label(m->name)) {
        return ZOIB_ELIMIT;
    }

    p[0] = ZPM_NODE;
    zput_le(p + 1, m->id, 4);
    zput_le(p + 5, m->code, 2);
    p[7] = m->page;
    p[8] = m->key;
    p[9] = m->color;
    memcpy(p + 10, m->options, ZPM_OPTIONS);
    return ZOIB_OK;
}

static zoib_result jack_record(uint8_t index, uint8_t dir, uint8_t type,
                                const char *name, void *ctx)
{
    (void)ctx;

    uint8_t *p = reserve(4);

    if (!p || !label(name)) {
        return ZOIB_ELIMIT;
    }

    p[0] = ZPM_JACK;
    p[1] = index;
    p[2] = dir;
    p[3] = type;
    return ZOIB_OK;
}

static zoib_result wire_record(struct zpatch_port a, struct zpatch_port b,
                                unsigned value, void *ctx)
{
    (void)ctx;

    uint8_t *p = reserve(9);

    if (!p) {
        return ZOIB_ELIMIT;
    }

    p[0] = ZPM_WIRE;
    memcpy(p + 1, &a, 3);
    memcpy(p + 4, &b, 3);
    zput_le(p + 7, value, 2);
    return ZOIB_OK;
}

struct type_page {
    unsigned skip, next;
    int more;
};

static zoib_result page_record(const struct zpatch_type *t, void *ctx)
{
    struct type_page *page = ctx;

    if (page->skip) {
        --page->skip;
        return ZOIB_OK;
    }
    if (page->more) {
        return ZOIB_OK;
    }

    unsigned start = s.length;
    zoib_result r = type_record(t);
    if (r == ZOIB_ELIMIT && start) {
        /* Retry this entire record on the next page. */
        s.length = start;
        page->more = 1;
        return ZOIB_OK;
    }
    if (r == ZOIB_OK) {
        ++page->next;
    }
    return r;
}

static zoib_result types(uint32_t previous, unsigned next_type)
{
    struct type_page page = { .skip = next_type, .next = next_type };
    uint32_t generation;
    zoib_result r = zpm_imports.graph->types(page_record, &page, &generation);

    if (r != ZOIB_OK) {
        return r;
    }
    if (previous && generation != s.generation) {
        return ZOIB_ESTALE;
    }
    if (previous && !s.length) {
        return ZOIB_EBADMSG;
    }
    s.generation = generation;
    s.next_type = page.more ? page.next : 0;
    return ZOIB_OK;
}

static zoib_result snapshot(unsigned op)
{
    if (op == GRAPH) {
        const struct zpatch_visitor visit = { node_record, jack_record, wire_record };

        s.length = 4;
        return zpm_imports.graph->graph(&visit, 0, s.image);
    }
    if (op == PARAMS) {
        return zpm_imports.graph->params(collect, s.image);
    }

    zoib_result r = zpm_imports.graph->capture(s.image);
    if (r != ZOIB_OK) {
        return r;
    }
    if (s.image[0] < ZPATCH_MIN || s.image[0] >= ZPATCH_WORDS) {
        return ZOIB_EBADMSG;
    }
    s.length = s.image[0] * 4;
    return ZOIB_OK;
}


/* Activation borrows the image until the provider reports a terminal result.
 * status() only observes; stock advances the job at the graph hook. */
static zoib_result activation_status(int *pending)
{
    zoib_result r = zpm_imports.graph->status(pending);

    if (r != ZOIB_OK || !*pending) {
        s.phase = IDLE;
    }
    return r;
}

static zoib_result start_ready(void)
{
    if (s.phase == ACTIVATING) {
        int pending;
        zoib_result r = activation_status(&pending);
        if (r != ZOIB_OK) {
            return r;
        }
        if (pending) {
            return ZOIB_EBUSY;
        }
    }
    return s.ticket == 0xffffffffu ? ZOIB_ELIMIT : ZOIB_OK;
}

static zoib_result activation_reply(uint8_t *p, unsigned *size, int pending)
{
    p[0] = pending ? ZPM_PENDING : ZPM_DONE;
    *size = pending ? 5 : 1;
    if (pending) {
        zput_le(p + 1, s.ticket, 4);
    }
    return ZOIB_OK;
}

static zoib_result start_transfer(uint8_t *p, unsigned op, const uint8_t *a, unsigned len,
                                  unsigned *size)
{
    if (len != (op == BEGIN ? 6u : op == TYPES ? 4u : 0u)) {
        return ZOIB_EINVAL;
    }
    unsigned length = op == BEGIN ? zget_le(a, 2) : 0;
    uint32_t previous = op == TYPES ? zget_le(a, 4) : 0;
    if (op == BEGIN && (length < ZPM_MIN_BYTES || length >= sizeof s.image || length % 4)) {
        return ZOIB_ELIMIT;
    }
    if (previous && (s.phase != DOWNLOAD || previous != s.ticket || !s.next_type)) {
        return ZOIB_ETICKET;
    }
    zoib_result r = start_ready();
    if (r != ZOIB_OK) {
        return r;
    }

    unsigned next_type = previous ? s.next_type : 0;
    /* The old ticket cannot survive reuse of the image, even on failure. */
    s.phase = IDLE;
    s.buffered = s.received = s.length = s.next_type = 0;
    if (op == BEGIN) {
        r = zpm_imports.graph->begin();
        if (r != ZOIB_OK) {
            return r;
        }
        s.length = length;
        s.sum = zget_le(a + 2, 4);
        memset(s.image, 0, sizeof s.image);
        s.phase = UPLOAD;
    } else {
        r = op == TYPES ? types(previous, next_type) : snapshot(op);
        if (r != ZOIB_OK) {
            return r;
        }
        s.sum = ztransfer_adler(1, (const uint8_t *)s.image, s.length);
        s.phase = DOWNLOAD;
    }

    zput_le(zput_le(zput_le(p, ++s.ticket, 4), s.length, 2), s.sum, 4);
    *size = 10;
    if (op == TYPES) {
        p[10] = s.next_type != 0;
        *size = 11;
    }
    return ZOIB_OK;
}

/* Single reads and writes are independent of any transfer ticket. */
static zoib_result parameter(uint8_t *p, unsigned op, const uint8_t *a, unsigned len,
                             unsigned *size)
{
    unsigned extra = op == INSPECT ? 0 : op == SET ? 2 : op == COMPARE_SET ? 4 : 8;

    if (len != 3 + extra && len != 6 + extra) {
        return ZOIB_EINVAL;
    }
    struct zpatch_address address = { .cable = len == 6 + extra };

    memcpy(&address.first, a, 3);
    if (address.cable) {
        memcpy(&address.second, a + 3, 3);
    }

    struct zpatch_change change = { .conditional = extra >= 4 };
    const uint8_t *values = a + len - extra;

    if (extra) {
        change.value = zget_le(values, 2);
    }
    if (change.conditional) {
        change.expected = zget_le(values + 2, 2);
    }
    if (op == GUARDED_SET) {
        change.revision = zget_le(values + 4, 4);
        if (!change.revision) {
            return ZOIB_EINVAL;
        }
    }

    struct zpatch_param out;
    zoib_result r = zpm_imports.graph->param(&address, extra ? &change : 0, &out);
    if (r == ZOIB_OK) {
        *size = encode(p, &out);
    }
    return r;
}

static zoib_result observe(uint8_t *p, const uint8_t *a, unsigned len, unsigned *size)
{
    if (len && (len != 1 || a[0] != ZPM_OBSERVE_DSP)) {
        return ZOIB_EINVAL;
    }
    struct zpatch_observation obs;
    zoib_result r = zpm_imports.graph->observe(&obs);
    if (r != ZOIB_OK) {
        return r;
    }
    zput_le(zput_le(zput_le(p, obs.revision, 4), obs.values, 4), obs.slot, 4);
    p[12] = obs.page;
    p[13] = obs.selected;
    unsigned n = 14;
    if (obs.selected) {
        memcpy(p + n, &obs.focus, 3);
        n += 3;
    }
    if (len) {
        zput_le(zput_le(p + n, obs.meter, 2), obs.block_cycles, 4);
        n += 6;
    }
    *size = n;
    return ZOIB_OK;
}

static zoib_result edit_graph(uint8_t *p, const uint8_t *a, unsigned len, unsigned *size)
{
    if (len < ZPM_EDIT_SIZE) {
        return ZOIB_EINVAL;
    }
    unsigned extra = len - ZPM_EDIT_SIZE;
    unsigned op = a[4];
    int connect = op == ZPM_CONNECT;
    if (extra && (connect ? extra != 2 : extra != 1 ||
                  (op != ZPM_INSERT && op != ZPM_CONFIGURE))) {
        return ZOIB_EINVAL;
    }
    unsigned code = zget_le(a + ZPM_EDIT_CODE_OFFSET, 2);
    if (code >= ZPATCH_TYPE_LIMIT || code == ZMOD_VENDOR_ID) {
        return ZOIB_EMODULE;
    }
    struct zpatch_edit edit = {
        .revision = zget_le(a, 4),
        .op = op,
        .code = code,
        .mask = a[ZPM_EDIT_CODE_OFFSET + 2],
        .color = extra == 1 ? a[ZPM_EDIT_SIZE] : 0,
        .strength = extra == 2 ? zget_le(a + ZPM_EDIT_SIZE, 2) : connect ? 10000 : 0,
    };
    memcpy(&edit.first, a + 5, 3);
    memcpy(&edit.second, a + 8, 3);
    memcpy(edit.options, a + ZPM_EDIT_CODE_OFFSET + 3, ZPM_OPTIONS);

    zoib_result r = start_ready();
    if (r != ZOIB_OK) {
        return r;
    }
    int pending;
    r = zpm_imports.graph->edit(&edit, &pending);
    if (r != ZOIB_OK) {
        return r;
    }
    s.phase = pending ? ACTIVATING : IDLE;
    if (pending) {
        ++s.ticket;
    }
    return activation_reply(p, size, pending);
}

static zoib_result read_block(uint8_t *p, const uint8_t *in, unsigned raw, unsigned *size)
{
    if (raw > ZTRANSFER_CHUNK) {
        raw = ZTRANSFER_CHUNK;
    }
    unsigned encoded = sizeof s.block;
    s.buffered = 0;
    int rc = mz_compress(s.block, &encoded, in, raw);
    if (rc && rc != -5) { /* MZ_BUF_ERROR: send raw bytes instead */
        return rc == -4 ? ZOIB_ENOMEM : ZOIB_EIO;
    }
    if (rc || encoded >= raw) {
        memcpy(s.block, in, raw);
        encoded = raw;
    }
    if (!encoded) {
        return ZOIB_EIO;
    }
    s.buffered = encoded;
    zput_le(p, encoded, 2);
    *size = 2;
    return ZOIB_OK;
}

static zoib_result write_block(uint8_t *out, unsigned raw, uint32_t sum)
{
    if (raw == s.buffered) {
        if (ztransfer_adler(1, s.block, raw) != sum) {
            return ZOIB_EINTEGRITY;
        }
        memcpy(out, s.block, raw);
    } else {
        zoib_result r = ztransfer_decode(s.block, s.buffered, out, raw, sum);
        if (r != ZOIB_OK) {
            return r;
        }
    }
    s.received += raw;
    s.buffered = 0;
    return ZOIB_OK;
}

static zoib_result transfer(uint8_t *p, unsigned op, const uint8_t *a, unsigned len,
                             unsigned *size)
{
    unsigned expected = op == COMMIT || op == STATUS ? 4 : op == BLOCK ? 12 : 6;
    if (op == DATA ? (len <= 6 || len > 6 + FRAGMENT) : len != expected) {
        return ZOIB_EINVAL;
    }
    enum phase phase = op == STATUS ? ACTIVATING : op == READ || op == FETCH ? DOWNLOAD : UPLOAD;
    if (s.phase != phase || zget_le(a, 4) != s.ticket) {
        return ZOIB_ETICKET;
    }
    unsigned pos = len >= 6 ? zget_le(a + 4, 2) : 0;
    uint8_t *bytes = (uint8_t *)s.image;

    switch (op) {
    case STATUS: {
        int pending;
        zoib_result r = activation_status(&pending);
        return r != ZOIB_OK ? r : activation_reply(p, size, pending);
    }
    case READ:
        if (pos >= s.length || pos % ZTRANSFER_CHUNK) {
            return ZOIB_EINVAL;
        }
        return read_block(p, bytes + pos, s.length - pos, size);
    case FETCH: {
        if (pos >= s.buffered) {
            return ZOIB_EINVAL;
        }
        unsigned n = s.buffered - pos;
        if (n > FRAGMENT) {
            n = FRAGMENT;
        }
        memcpy(p, s.block + pos, n);
        *size = n;
        return ZOIB_OK;
    }
    case DATA:
        if (pos != s.buffered || pos > sizeof s.block || len - 6 > sizeof s.block - pos) {
            return ZOIB_EINVAL;
        }
        memcpy(s.block + pos, a + 6, len - 6);
        s.buffered += len - 6;
        *size = 0;
        return ZOIB_OK;
    case BLOCK: {
        unsigned raw = zget_le(a + 6, 2);
        if (pos != s.received || pos >= s.length || !s.buffered ||
            !raw || raw > ZTRANSFER_CHUNK || raw > s.length - pos) {
            return ZOIB_EINVAL;
        }
        zoib_result r = write_block(bytes + pos, raw, zget_le(a + 8, 4));
        if (r == ZOIB_OK) {
            *size = 0;
        }
        return r;
    }
    case COMMIT: {
        if (s.buffered || s.received != s.length) {
            return ZOIB_EINVAL;
        }
        s.phase = IDLE;
        if (ztransfer_adler(1, bytes, s.length) != s.sum) {
            return ZOIB_EINTEGRITY;
        }
        int pending;
        zoib_result r = zpm_imports.graph->replace(s.image, s.length / 4, &pending);
        if (r != ZOIB_OK) {
            return r;
        }
        if (pending) {
            s.phase = ACTIVATING;
        }
        return activation_reply(p, size, pending);
    }
    default:
        return ZOIB_ENOTSUP;
    }
}

static zoib_result command(uint8_t *p, unsigned length, unsigned *size)
{
    if (!length || length > ZL_MAX_PAYLOAD) {
        return ZOIB_EINVAL;
    }
    if (p[0] != ZPM_PROTO) {
        return ZOIB_EVERSION;
    }
    if (length < 2) {
        return ZOIB_EINVAL;
    }
    const uint8_t *a = p + 2;
    unsigned len = length - 2;
    unsigned op = p[1];

    switch (op) {
    case INSPECT:
    case SET:
    case COMPARE_SET:
    case GUARDED_SET:
        return parameter(p, op, a, len, size);
    case OBSERVE:
        return observe(p, a, len, size);
    case REVISION: {
        if (len) {
            return ZOIB_EINVAL;
        }
        unsigned revision;
        zoib_result r = zpm_imports.graph->graph(0, 0, &revision);
        if (r == ZOIB_OK) {
            zput_le(p, revision, 4);
            *size = 4;
        }
        return r;
    }
    case FEATURES:
        if (len) {
            return ZOIB_EINVAL;
        }
        zput_le(p, ZPM_FEATURE_COLOR | ZPM_FEATURE_STRENGTH | ZPM_FEATURE_CV, 4);
        *size = 4;
        return ZOIB_OK;
    case SAMPLE_CV: {
        if (len != 7) {
            return ZOIB_EINVAL;
        }
        struct zpatch_port port;
        struct zpatch_cv sample;
        memcpy(&port, a + 4, 3);
        zoib_result r = zpm_imports.graph->cv(port, zget_le(a, 4), &sample);
        if (r == ZOIB_OK) {
            p[0] = sample.input;
            zput_le(zput_le(p + 1, sample.input ? sample.knob : 0, 2), sample.signal, 4);
            *size = 7;
        }
        return r;
    }
    case EDIT:
        return edit_graph(p, a, len, size);
    case SNAPSHOT:
    case PARAMS:
    case GRAPH:
    case TYPES:
    case BEGIN:
        return start_transfer(p, op, a, len, size);
    case READ:
    case FETCH:
    case DATA:
    case BLOCK:
    case COMMIT:
    case STATUS:
        return transfer(p, op, a, len, size);
    default:
        return ZOIB_ENOTSUP;
    }
}

zoib_result zoib_init(const void *previous)
{
    if (previous) {
        return ZOIB_ENOTSUP;
    }

    return zpm_imports.midi->subscribe(ZPM_SERVICE, command);
}
