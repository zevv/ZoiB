/* SDK peer of the PATCHMID v3 service. */
#include "snapshot.h"
#include "zmod_variant.h"
#include "../../records.hh"
#include <algorithm>
#include <zlib.h>

static_assert(ZOIB_PATCH_SIZE == ZPM_IMAGE_BYTES, "patch size");
static_assert(sizeof(zoib_port) == 3, "port triple");
static_assert(ZOIB_INSERT == ZPM_INSERT && ZOIB_DELETE == ZPM_DELETE && ZOIB_MOVE == ZPM_MOVE &&
               ZOIB_CONFIGURE == ZPM_CONFIGURE && ZOIB_CONNECT == ZPM_CONNECT &&
               ZOIB_DISCONNECT == ZPM_DISCONNECT, "wire operation codes");
static_assert(ZOIB_OPTIONS == ZPM_OPTIONS, "option bytes");
struct zoib_patch {
    zoib_session *session;
    uint8_t block[ZTRANSFER_CHUNK];
    uint8_t image[ZPM_IMAGE_BYTES];
};

static zoib_result exchange(zoib_session *s, PatchOp op, const uint8_t *args, unsigned size,
                            struct reply *out)
{
    return request(s, ZPM_SERVICE, ZPM_PROTO, (unsigned)op, args, size, out);
}

zoib_result zoib_patch_create(zoib_session *s, zoib_patch **out)
{
    if (!s || !out) {
        return ZOIB_EINVAL;
    }
    auto patch = zoib::allocate<zoib_patch>(1);
    if (!patch) {
        return ZOIB_ENOMEM;
    }
    patch[0].session = s;
    *out = patch.release();
    return ZOIB_OK;
}

void zoib_patch_destroy(zoib_patch *patch) { free(patch); }

static int valid(const struct zoib_address *a, unsigned value)
{
    return valid_port(a->first) && (!a->cable || (a->cable == 1 && valid_port(a->second) && value <= 11200));
}

static zoib_result parameter(struct reply *r, struct zoib_parameter *out)
{
    if (r->size < 6 || r->data[0] > 1 || (r->data[0] && r->size < 9)) {
        return ZOIB_EBADMSG;
    }
    zoib_parameter v{};
    v.address.cable = r->data[0];
    v.value = get16(r->data + 1);
    memcpy(&v.address.first, r->data + 3, 3);
    if (v.address.cable) {
        memcpy(&v.address.second, r->data + 6, 3);
    }
    unsigned n = v.address.cable ? 9 : 6;
    r->data += n;
    r->size -= n;
    if (!valid(&v.address, v.value) || !label(r, 16, &v.module) || !label(r, 16, &v.jack) ||
        (v.address.cable ? !label(r, 16, &v.target_module) || !label(r, 16, &v.target_jack)
                         : !label(r, 16, &v.display))) {
        return ZOIB_EBADMSG;
    }
    *out = v;
    return ZOIB_OK;
}

static zoib_result param(zoib_patch *patch, const struct zoib_address *a, const uint16_t *value,
                         const uint16_t *expected, uint32_t revision, struct zoib_parameter *out)
{
    if (!patch || !out || !a || !valid(a, value ? *value : 0) || (expected && !valid(a, *expected))) {
        return ZOIB_EINVAL;
    }
    uint8_t args[14];
    memcpy(args, &a->first, 3);
    if (a->cable) {
        memcpy(args + 3, &a->second, 3);
    }
    unsigned n = a->cable ? 6 : 3;
    if (value) {
        put16(args + n, *value);
        n += 2;
    }
    if (expected) {
        put16(args + n, *expected);
        n += 2;
    }
    if (revision) {
        put32(args + n, revision);
        n += 4;
    }
    struct reply r;
    PatchOp op = revision ? PatchOp::GuardedSet :
                 expected ? PatchOp::CompareSet : value ? PatchOp::Set : PatchOp::Inspect;
    zoib_result rc = exchange(patch->session, op, args, n, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    struct zoib_parameter v;
    rc = parameter(&r, &v);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (r.size || v.address.cable != a->cable || memcmp(&v.address.first, &a->first, 3) ||
        (a->cable && memcmp(&v.address.second, &a->second, 3)) || (value && v.value != *value)) {
        return ZOIB_EBADMSG;
    }
    *out = v;
    return ZOIB_OK;
}

zoib_result zoib_patch_read(zoib_patch *patch, const struct zoib_address *a, struct zoib_parameter *out)
{
    return param(patch, a, nullptr, nullptr, 0, out);
}

zoib_result zoib_patch_set(zoib_patch *patch, const struct zoib_address *a, uint16_t value,
                           const uint16_t *expected, struct zoib_parameter *out)
{
    return param(patch, a, &value, expected, 0, out);
}

zoib_result zoib_patch_set_at(zoib_patch *patch, const struct zoib_address *a, uint16_t value,
                              uint16_t expected, uint32_t revision)
{
    struct zoib_parameter ignored;
    return revision ? param(patch, a, &value, &expected, revision, &ignored) : ZOIB_EINVAL;
}

zoib_result zoib_patch_observe(zoib_patch *patch, struct zoib_observation *out)
{
    if (!patch || !out) {
        return ZOIB_EINVAL;
    }
    struct reply r;
    const uint8_t dsp = ZPM_OBSERVE_DSP;
    zoib_result rc = exchange(patch->session, PatchOp::Observe, &dsp, 1, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    const uint8_t *p = r.data;
    if (r.size < 14 || !get32(p) || p[12] >= 64 || p[13] > 1 ||
        r.size != 20u + 3u * p[13]) {
        return ZOIB_EBADMSG;
    }
    struct zoib_observation obs = { .revision = get32(p), .values = get32(p + 4),
        .slot = get32(p + 8), .page = p[12], .selected = p[13] };
    if (obs.selected) {
        memcpy(&obs.focus, p + 14, 3);
        if (!valid_port(obs.focus)) {
            return ZOIB_EBADMSG;
        }
    }
    const uint8_t *tail = p + r.size - 6;
    unsigned meter = get16(tail);
    /* Same budget and truncation as 5.41 at 0x388b8..0x388e0. The grid
     * peak lags an insertion and stops updating on the jack screen. */
    float block = (float)get32(tail + 2) * 1000.0f / 471859.1875f;
    if (block > UINT16_MAX) {
        return ZOIB_EBADMSG;
    }
    int latest = obs.selected || (unsigned)block > meter;
    obs.dsp_source = latest ? ZOIB_DSP_BLOCK : ZOIB_DSP_METER;
    obs.dsp_tenths = latest ? (uint16_t)block : meter;
    *out = obs;
    return ZOIB_OK;
}

static zoib_result download(zoib_patch *patch, PatchOp op, uint32_t previous,
                            struct reply *out, uint32_t *next)
{
    zoib_session *s = patch->session;
    uint8_t args[6];
    put32(args, previous);
    int types = op == PatchOp::Types;
    struct reply r;
    zoib_result rc = exchange(s, op, types ? args : nullptr, types ? 4 : 0, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (r.size != (types ? 11u : 10u)) {
        return ZOIB_EBADMSG;
    }
    uint32_t ticket = get32(r.data);
    unsigned size = get16(r.data + 4);
    uint32_t sum = get32(r.data + 6);
    unsigned more = types ? r.data[10] : 0;
    if (ticket <= previous || size > ZPM_IMAGE_BYTES || more > 1 || (!size && (previous || more)) ||
        (op == PatchOp::Snapshot && (size < ZPM_MIN_BYTES || size == ZPM_IMAGE_BYTES || size % 4))) {
        return ZOIB_EBADMSG;
    }
    /* The next request invalidates the borrowed header. */
    put32(args, ticket);
    for (unsigned off = 0; off < size; off += ZTRANSFER_CHUNK) {
        unsigned raw = smaller(ZTRANSFER_CHUNK, size - off);
        put16(args + 4, off);
        rc = exchange(s, PatchOp::Read, args, sizeof args, &r);
        if (rc != ZOIB_OK) {
            return rc;
        }
        if (r.size != 2) {
            return ZOIB_EBADMSG;
        }
        unsigned encoded = get16(r.data);
        if (!encoded || encoded > raw) {
            return ZOIB_EBADMSG;
        }
        for (unsigned pos = 0; pos < encoded; pos += FRAGMENT) {
            put16(args + 4, pos);
            rc = exchange(s, PatchOp::Fetch, args, sizeof args, &r);
            if (rc != ZOIB_OK) {
                return rc;
            }
            if (r.size != smaller(FRAGMENT, encoded - pos)) {
                return ZOIB_EBADMSG;
            }
            memcpy(patch->block + pos, r.data, r.size);
        }
        if (encoded == raw) {
            memcpy(patch->image + off, patch->block, raw);
        } else {
            uLong in = encoded, decoded = raw;
            int zr = uncompress2(patch->image + off, &decoded, patch->block, &in);
            if (zr == Z_MEM_ERROR) {
                return ZOIB_ENOMEM;
            }
            if (zr != Z_OK || in != encoded || decoded != raw) {
                return ZOIB_EDECODE;
            }
        }
    }
    if (adler32(1, patch->image, size) != sum) {
        return ZOIB_EINTEGRITY;
    }
    *out = { patch->image, size };
    if (next) {
        *next = more ? ticket : 0;
    }
    return ZOIB_OK;
}

zoib_result patch_snapshot(zoib_patch *patch, PatchOp op, struct reply *out)
{
    if (!patch || !out || (op != PatchOp::Snapshot && op != PatchOp::Params && op != PatchOp::Graph)) {
        return ZOIB_EINVAL;
    }
    return download(patch, op, 0, out, nullptr);
}

zoib_result patch_type_page(zoib_patch *patch, uint32_t previous, struct reply *page, uint32_t *next)
{
    if (!patch || !page || !next) {
        return ZOIB_EINVAL;
    }
    return download(patch, PatchOp::Types, previous, page, next);
}

zoib_result zoib_patch_params(zoib_patch *patch, zoib_param_fn visit, void *ctx)
{
    uint32_t ignored;
    return zoib_patch_params_with_hash(patch, visit, ctx, &ignored);
}

zoib_result zoib_patch_params_with_hash(zoib_patch *patch, zoib_param_fn visit, void *ctx, uint32_t *hash)
{
    if (!patch || !visit || !hash) {
        return ZOIB_EINVAL;
    }
    struct reply records;
    zoib_result rc = patch_snapshot(patch, PatchOp::Params, &records);
    if (rc != ZOIB_OK) return rc;
    uint32_t fingerprint = ZPM_VALUES_SEED;
    if (!records.size) {
        *hash = fingerprint;
        return ZOIB_OK;
    }
    /* Don't publish a partial snapshot if a later record is malformed or
     * duplicates an earlier address. The shortest valid record is 9 bytes. */
    auto values = zoib::allocate<zoib_parameter>(records.size / 9 + 1);
    if (!values) {
        return ZOIB_ENOMEM;
    }
    unsigned count = 0;
    while (records.size) {
        auto &p = values[count];
        rc = parameter(&records, &p);
        if (rc != ZOIB_OK) return rc;
        fingerprint = zpm_hash_value(fingerprint, p.value, p.address.cable);
        ++count;
    }
    std::span params(values.get(), count);
    std::sort(params.begin(), params.end(), [](const auto &a, const auto &b) {
        return zoib::order(a.address, b.address) < 0;
    });
    for (unsigned i = 1; i < count; ++i) {
        if (!zoib::order(params[i - 1].address, params[i].address)) return ZOIB_EBADMSG;
    }
    for (const auto &p : params) {
        rc = visit(ctx, &p);
        if (rc != ZOIB_OK) return rc;
    }
    *hash = fingerprint;
    return ZOIB_OK;
}

zoib_result zoib_patch_get(zoib_patch *patch, void *image, size_t capacity)
{
    if (!patch || !image || capacity < ZPM_IMAGE_BYTES) {
        return ZOIB_EINVAL;
    }
    struct reply r;
    zoib_result rc = patch_snapshot(patch, PatchOp::Snapshot, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (get32(r.data) != r.size / 4) {
        return ZOIB_EBADMSG;
    }
    memcpy(image, r.data, r.size);
    memset((uint8_t *)image + r.size, 0, ZPM_IMAGE_BYTES - r.size);
    return ZOIB_OK;
}

static zoib_result activate(zoib_session *s, PatchOp op, const uint8_t *args, unsigned size,
                            uint32_t ticket)
{
    struct reply r;
    zoib_result rc = exchange(s, op, args, size, &r);
    uint64_t start;
    for (int first = 1;; first = 0) {
        if (rc != ZOIB_OK) {
            return rc;
        }
        if (r.size == 1 && r.data[0] == ZPM_DONE) {
            return ZOIB_OK;
        }
        if (r.size != 5 || r.data[0] != ZPM_PENDING) {
            return ZOIB_EBADMSG;
        }
        uint32_t job = get32(r.data + 1);
        if (!job || (ticket && job != ticket)) {
            return ZOIB_EBADMSG;
        }
        ticket = job;
        if (first) {
            rc = session_now_ms(s, &start);
            if (rc != ZOIB_OK) {
                return rc;
            }
        }
        rc = session_delay_ms(s, 2);
        if (rc != ZOIB_OK) {
            return rc;
        }
        uint64_t now;
        rc = session_now_ms(s, &now);
        if (rc != ZOIB_OK) {
            return rc;
        }
        if (now < start) {
            return ZOIB_EIO;
        }
        if (now - start >= 15000) {
            return ZOIB_ETIMEDOUT;
        }
        uint8_t status[4];
        put32(status, ticket);
        rc = exchange(s, PatchOp::Status, status, sizeof status, &r);
    }
}

zoib_result zoib_patch_revision(zoib_patch *patch, uint32_t *out)
{
    if (!patch || !out) {
        return ZOIB_EINVAL;
    }
    struct reply r;
    zoib_result rc = exchange(patch->session, PatchOp::Revision, nullptr, 0, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (r.size != 4 || !get32(r.data)) {
        return ZOIB_EBADMSG;
    }
    *out = get32(r.data);
    return ZOIB_OK;
}

static_assert(ZOIB_PATCH_COLOR == ZPM_FEATURE_COLOR && ZOIB_PATCH_STRENGTH == ZPM_FEATURE_STRENGTH &&
               ZOIB_PATCH_CV == ZPM_FEATURE_CV, "patch features");

zoib_result zoib_patch_features(zoib_patch *patch, uint32_t *out)
{
    if (!patch || !out) {
        return ZOIB_EINVAL;
    }
    struct reply r;
    zoib_result rc = exchange(patch->session, PatchOp::Features, nullptr, 0, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (r.size != 4) {
        return ZOIB_EBADMSG;
    }
    *out = get32(r.data);
    return ZOIB_OK;
}

zoib_result zoib_patch_cv(zoib_patch *patch, const struct zoib_port *port, uint32_t revision,
                          struct zoib_cv *out)
{
    if (!patch || !port || !valid_port(*port) || !revision || !out) {
        return ZOIB_EINVAL;
    }
    uint8_t p[7];
    put32(p, revision);
    memcpy(p + 4, port, 3);
    struct reply r;
    zoib_result rc = exchange(patch->session, PatchOp::SampleCv, p, sizeof p, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (r.size != 7 || r.data[0] > 1 || (!r.data[0] && get16(r.data + 1))) {
        return ZOIB_EBADMSG;
    }
    *out = { .signal = (int32_t)get32(r.data + 3), .knob = (uint16_t)get16(r.data + 1),
             .input = r.data[0] };
    return ZOIB_OK;
}

static zoib_result edit(zoib_patch *patch, const struct zoib_edit *e, const uint16_t *strength)
{
    if (!patch || !e || !e->revision || (unsigned)e->operation > ZOIB_DISCONNECT) {
        return ZOIB_EINVAL;
    }
    int wire = e->operation == ZOIB_CONNECT || e->operation == ZOIB_DISCONNECT;
    if (!valid_port(e->first) || !valid_port(e->second) ||
        (!wire && (e->first.jack || e->second.jack || e->first.page >= 64 || e->second.page >= 64)) ||
        (!wire && e->operation != ZOIB_MOVE && (e->second.page || e->second.key)) ||
        e->code >= 2 * ZOIB_CUSTOM_TYPE || e->code == ZMOD_VENDOR_ID ||
        (e->operation != ZOIB_INSERT && e->code) ||
        e->color > 15 || (e->operation == ZOIB_CONFIGURE && !e->mask && !e->color) ||
        (e->operation != ZOIB_INSERT && e->operation != ZOIB_CONFIGURE && (e->mask || e->color))) {
        return ZOIB_EINVAL;
    }
    uint8_t p[ZPM_EDIT_SIZE + 2]{};
    put32(p, e->revision);
    p[4] = e->operation;
    memcpy(p + 5, &e->first, 3);
    memcpy(p + 8, &e->second, 3);
    put16(p + ZPM_EDIT_CODE_OFFSET, e->code);
    p[ZPM_EDIT_CODE_OFFSET + 2] = e->mask;
    for (unsigned i = 0; i < sizeof e->options; ++i) {
        if (e->mask & (1u << i)) {
            p[ZPM_EDIT_CODE_OFFSET + 3 + i] = e->options[i];
        }
    }
    if (strength) {
        put16(p + ZPM_EDIT_SIZE, *strength);
    } else {
        p[ZPM_EDIT_SIZE] = e->color;
    }
    return activate(patch->session, PatchOp::Edit, p, ZPM_EDIT_SIZE + (strength ? 2 : !!e->color), 0);
}

zoib_result zoib_patch_edit(zoib_patch *patch, const struct zoib_edit *e)
{
    return edit(patch, e, nullptr);
}

zoib_result zoib_patch_connect_at(zoib_patch *patch, const struct zoib_wire *wire, uint32_t revision)
{
    if (!wire || wire->strength > 11200) {
        return ZOIB_EINVAL;
    }
    struct zoib_edit e = { .revision = revision, .operation = ZOIB_CONNECT,
                           .first = wire->source, .second = wire->target };
    return edit(patch, &e, &wire->strength);
}

zoib_result zoib_patch_put(zoib_patch *patch, const void *image, size_t size)
{
    if (!patch || !image || size != ZPM_IMAGE_BYTES) {
        return ZOIB_EINVAL;
    }
    auto *src = (const uint8_t *)image;
    uint32_t words = get32(src);
    if (words < ZPM_MIN_BYTES / 4 || words >= ZPM_IMAGE_BYTES / 4) {
        return ZOIB_EINVAL;
    }
    unsigned used = words * 4;
    zoib_session *s = patch->session;
    uint8_t p[6 + FRAGMENT];
    put16(p, used);
    put32(p + 2, adler32(1, src, used));
    struct reply r;
    zoib_result rc = exchange(s, PatchOp::Begin, p, 6, &r);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (r.size != 10 || !get32(r.data) || memcmp(p, r.data + 4, 6)) {
        return ZOIB_EBADMSG;
    }
    uint32_t ticket = get32(r.data);
    put32(p, ticket);
    for (unsigned off = 0; off < used; off += ZTRANSFER_CHUNK) {
        unsigned raw = smaller(ZTRANSFER_CHUNK, used - off), encoded;
        rc = encode_chunk(src + off, raw, patch->block, &encoded);
        if (rc != ZOIB_OK) {
            return rc;
        }
        for (unsigned at = 0; at < encoded; at += FRAGMENT) {
            unsigned n = smaller(FRAGMENT, encoded - at);
            put16(p + 4, at);
            memcpy(p + 6, patch->block + at, n);
            rc = exchange(s, PatchOp::Data, p, 6 + n, nullptr);
            if (rc != ZOIB_OK) {
                return rc;
            }
        }
        put16(p + 4, off);
        put16(p + 6, raw);
        put32(p + 8, adler32(1, src + off, raw));
        rc = exchange(s, PatchOp::Block, p, 12, nullptr);
        if (rc != ZOIB_OK) {
            return rc;
        }
    }
    return activate(s, PatchOp::Commit, p, 4, ticket);
}
