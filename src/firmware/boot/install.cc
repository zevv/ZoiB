/* One foreground writer. Only active generations are linked; nothing is freed. */

#include "install.h"
#include "fs.h"
#include "zoib_sched.h"

extern const uint8_t zoib_mutable[];

struct zoib_node {
    uint32_t next, crc;
};
ZOIB_ASSERT(sizeof(struct zoib_node) == ZOIB_NODE_BYTES, zoib_node_size);

struct zoib_publication {
    uint32_t *link;
    uint32_t node, end;
};

/* Stable debugger name for offline traversal of the publication list. */
static uint32_t head __asm__("_head") = 0;
static uint32_t low = 0;
static int busy = 0;

/* A provisional file, or a read-only retry against an active generation.
 * Neither case borrows any caller data between writes. */
static struct {
    uint8_t *file;
    const struct zoib_node *retry;
    unsigned size, next, prefix;
    uint32_t crc, received_crc, adler;
} pending = { 0 };

static void clear_pending(void)
{
    pending.file = 0;
    pending.retry = 0;
}

void zoib_install_start(void)
{
    if (!low) {
        low = (uint32_t)(address_t)zoib_load_base;
    }
}

static int equal(const void *p, const void *q, unsigned n)
{
    const uint8_t *a = (const uint8_t *)p;
    const uint8_t *b = (const uint8_t *)q;

    while (n--) {
        if (*a++ != *b++) {
            return 0;
        }
    }

    return 1;
}

static struct zoib_node *node_at(uint32_t address)
{
    return (struct zoib_node *)(address_t)address;
}

static const uint8_t *node_file(const struct zoib_node *node)
{
    return (const uint8_t *)node + ZOIB_NODE_BYTES;
}

/* The matching node's incoming link, or the terminal link for an absent name. */
static uint32_t *find_link(const struct zpk_name *name)
{
    uint32_t *link = &head;

    while (*link) {
        struct zoib_node *node = node_at(*link);
        if (zpk_same_name(zpk_name_at(node_file(node) + ZPK_NAME_OFFSET), name)) {
            break;
        }
        link = &node->next;
    }
    return link;
}

zoib_result zoib_find_provider(const struct zpk_name *name, struct zoib_provider *out)
{
    if (!low) {
        return ZOIB_ENOENT;
    }
    zoib_result rc = zoib_find_builtin(name, out);
    if (rc != ZOIB_ENOENT) {
        return rc;
    }

    for (uint32_t address = head; address; address = node_at(address)->next) {
        const uint8_t *file = node_file(node_at(address));
        struct zpk_retained view;
        zpk_read_retained(file, &view);
        unsigned offset = view.body_offset + view.data_offset;

        for (unsigned i = 0; i < view.provides; ++i) {
            struct zpk_interface id;
            zpk_retained_interface(&view, i, &id);
            if (zpk_same_name(&id.name, name)) {
                *out = (struct zoib_provider){ id, file + offset };
                return ZOIB_OK;
            }
            offset += sizeof(uint32_t) * id.slots;
        }
    }
    return ZOIB_ENOENT;
}

void zoib_publish(const struct zoib_publication *publication)
{
    *publication->link = publication->node;
    low = publication->end;
}

/* Independent wire fingerprint, including the ZPK header checksum. */
static uint32_t fingerprint(uint32_t crc, const uint8_t *p, unsigned n)
{
    crc = ~crc;

    while (n--) {
        crc ^= *p++;

        for (unsigned i = 0; i < 8; ++i) {
            crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1u));
        }
    }

    return ~crc;
}

/* The first piece contains the whole checksum field; later pieces may
 * extend this Adler directly. Use the same excluded bytes as zpk_load. */
static uint32_t first_adler(const uint8_t *p, unsigned n)
{
    unsigned after = ZPK_SUM_OFFSET + 4;
    uint32_t adler = zoib_package_platform.adler32(1, p, ZPK_SUM_OFFSET);
    return zoib_package_platform.adler32(adler, p + after, n - after);
}

/* Charge the node and prefix before aligning the image. No trailing padding. */
static uint8_t *place(const struct zpk_geometry *geometry, uint32_t high)
{
    uint32_t cursor = low;
    if (cursor < ZOIB_LOAD_MIN || high > ZOIB_BASE || high < cursor ||
        high - cursor < ZOIB_NODE_BYTES || geometry->body_offset > high - cursor - ZOIB_NODE_BYTES) {
        return 0;
    }
    uint32_t unaligned = cursor + ZOIB_NODE_BYTES + geometry->body_offset;
    unsigned room = high - unaligned;
    unsigned pad = -unaligned & (ZOIB_LOAD_ALIGN - 1);
    /* Geometry bounds the stored body by the image, so this also fits the file. */
    if (pad > room || geometry->image_size > room - pad) {
        return 0;
    }

    return (uint8_t *)(address_t)(cursor + ZOIB_NODE_BYTES + pad);
}

zoib_result zoib_install_target(const uint8_t header[ZPK_HEADER], uint8_t **file, uint32_t high)
{
    if (busy) {
        return ZOIB_EBUSY;
    }
    clear_pending();
    if (!header || !file) {
        return ZOIB_EINVAL;
    }

    struct zpk_geometry geometry;
    zoib_result rc = zpk_parse_geometry(header, ZPK_HEADER, zoib_info.build_id, &geometry);
    if (rc != ZOIB_OK) {
        return rc;
    }
    uint8_t *target = place(&geometry, high);
    if (!target) {
        return ZOIB_ENOMEM;
    }
    *file = target;
    return ZOIB_OK;
}

zoib_result zoib_package_open(struct zoib_package *pkg, const void *bytes, unsigned size)
{
    if (!pkg || !bytes) {
        return ZOIB_EINVAL;
    }

    zoib_result rc = zpk_parse_metadata(bytes, size, size, zoib_info.build_id, &pkg->meta);
    if (rc == ZOIB_OK) {
        pkg->bytes = bytes;
    }
    return rc;
}

static void describe(const struct zoib_node *node, struct zoib_active *out)
{
    const uint8_t *file = node_file(node);
    struct zpk_retained view;
    zpk_read_retained(file, &view);
    memcpy(&out->name, view.name, sizeof out->name);
    memcpy(&out->kind, view.kind, sizeof out->kind);
    out->base = (uint32_t)(address_t)(file + view.body_offset);
    out->size = view.image_size;
    out->checksum = view.checksum;
    out->crc = node->crc;
}

static void delivered(const struct zoib_node *node, enum zoib_install_action action,
                      struct zoib_delivery *out)
{
    if (out) {
        out->action = action;
        describe(node, &out->active);
    }
}

static zoib_result fail(enum zoib_stage1_error_stage *failure_stage,
                        enum zoib_stage1_error_stage stage, zoib_result result)
{
    *failure_stage = stage;
    return result;
}

/* Shared by SD and runtime delivery with the foreground writer held. */
static zoib_result install(const struct zoib_package *pkg, const uint32_t *expected_crc,
                           uint32_t high, uint32_t *destination,
                           enum zoib_stage1_error_stage *failure_stage, struct zoib_delivery *out)
{
    const struct zpk_metadata *m = &pkg->meta;
    const struct zpk_contract *c = &m->contract;
    const void *previous = 0;
    zoib_retirement *retire = 0;

    struct zpk_geometry geometry;
    zoib_result rc = zpk_parse_geometry(pkg->bytes, ZPK_HEADER, zoib_info.build_id, &geometry);
    if (rc != ZOIB_OK) {
        return fail(failure_stage, ZOIB_DETAIL_LOAD, rc);
    }
    uint8_t *file = place(&geometry, high);
    if (!file || pkg->bytes != file) {
        return fail(failure_stage, ZOIB_DETAIL_LOAD, ZOIB_ENOMEM);
    }

    uint32_t crc = fingerprint(0, file, m->size);
    if (expected_crc && *expected_crc != crc) {
        return fail(failure_stage, ZOIB_DETAIL_LOAD, ZOIB_EINTEGRITY);
    }

    uint32_t *link = find_link(&m->name);
    struct zoib_node *old = node_at(*link);
    if (old) {
        const uint8_t *old_file = node_file(old);
        struct zpk_retained view;
        zpk_read_retained(old_file, &view);
        const uint8_t *old_base = old_file + view.body_offset;

        /* SD supplies the complete provisional file even for an exact retry. */
        if (old->crc == crc && view.body_offset == geometry.body_offset &&
            equal(old_file, file, geometry.body_offset)) {
            if (first_adler(file, m->size) != view.checksum) {
                return fail(failure_stage, ZOIB_DETAIL_LOAD, ZOIB_EINTEGRITY);
            }
            delivered(old, ZOIB_INSTALL_UNCHANGED, out);
            *destination = (uint32_t)(address_t)old_base;
            return ZOIB_OK;
        }

        /* Only a consumer can replace itself. Compare ordered wire imports,
         * with no exports or unused declaration slots in either range. */
        if (view.nhook || m->nhook || view.provides || c->provides || view.init == ~0u ||
            c->init == ~0u || view.data_offset == view.image_size || view.imports != c->imports ||
            !equal(view.interfaces, c->interfaces, c->imports * ZPK_INTERFACE_SIZE)) {
            return fail(failure_stage, ZOIB_DETAIL_BIND, ZOIB_EREBOOT);
        }

        previous = old_base + view.data_offset;
        if (view.retire != ~0u) {
            retire = (zoib_retirement *)(old_base + view.retire);
        }
    }

    struct zpk_layout layout;
    uint8_t *dst = file + geometry.body_offset;
    uint32_t base = (uint32_t)(address_t)dst;
    rc = zpk_load(file, m->size, zoib_info.build_id, dst, m->image_size, base,
                  &zoib_package_platform, &layout);
    if (rc != ZOIB_OK) {
        return fail(failure_stage, ZOIB_DETAIL_LOAD, rc);
    }

    /* Whole-word prefix extents keep the node word-aligned. */
    struct zoib_node *node = (struct zoib_node *)(file - ZOIB_NODE_BYTES);
    node->next = old ? old->next : 0;
    node->crc = crc;
    const struct zoib_publication publication = {
        .link = link, .node = (uint32_t)(address_t)node, .end = base + m->image_size,
    };
    zoib_initializer *init = c->init == ~0u ? 0 : (zoib_initializer *)(dst + c->init);
    /* Imports are target-word slots validated by zpk_load. */
    void *imports = c->imports ? dst + (layout.size - sizeof(uint32_t) * c->imports) : 0;

    const enum zoib_install_action action = old ? ZOIB_INSTALL_REPLACED : ZOIB_INSTALL_LOADED;
    zoib_result bound = zoib_bind(&publication, c, imports, init, &layout.hooks, previous);
    if (bound != ZOIB_OK) {
        return fail(failure_stage, ZOIB_DETAIL_BIND, bound);
    }

    /* The old generation is no longer active. Run package code outside any
     * IRQ mask; its retained image/instances are not freed. The new record
     * comes from this prepared node, not a lookup after publication. */
    if (retire) {
        zoib_package_retire(retire);
    }
    delivered(node, action, out);
    *destination = base;
    return ZOIB_OK;
}

zoib_result zoib_install(const struct zoib_package *pkg, const uint32_t *expected_crc,
                         uint32_t high, uint32_t *destination, enum zoib_stage1_error_stage *failure_stage)
{
    if (!pkg || !destination || !failure_stage) {
        return ZOIB_EINVAL;
    }
    if (busy) {
        return fail(failure_stage, ZOIB_DETAIL_BIND, ZOIB_EBUSY);
    }

    busy = 1;
    clear_pending();
    zoib_result result = install(pkg, expected_crc, high, destination, failure_stage, 0);
    busy = 0;
    return result;
}

static zoib_result begin(const uint8_t *bytes, unsigned length, uint32_t crc)
{
    struct zpk_geometry geometry;
    zoib_result rc = zpk_parse_geometry(bytes, ZPK_HEADER, zoib_info.build_id, &geometry);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (length > geometry.size) {
        return ZOIB_EINVAL;
    }

    const struct zoib_node *old = node_at(*find_link(zpk_name_at(bytes + ZPK_NAME_OFFSET)));
    if (old && old->crc == crc && equal(node_file(old), bytes, ZPK_HEADER)) {
        /* The header authorizes a read-only retry, not success. The rest of
         * the retained prefix and both original checksums must still match. */
        pending.retry = old;
        pending.received_crc = 0;
    } else {
        pending.file = place(&geometry, ZOIB_BASE);
        if (!pending.file) {
            return ZOIB_ENOMEM;
        }
    }
    pending.size = geometry.size;
    pending.prefix = geometry.body_offset;
    pending.next = 0;
    pending.crc = crc;
    return ZOIB_OK;
}

static zoib_result receive(uint32_t offset, const uint8_t *bytes, unsigned length, uint32_t crc,
                           struct zoib_delivery *out)
{
    if (!bytes || !length || !out || (!offset && length < ZPK_HEADER)) {
        return ZOIB_EINVAL;
    }
    if (!offset) {
        zoib_result rc = begin(bytes, length, crc);
        if (rc != ZOIB_OK) {
            return rc;
        }
    } else if ((!pending.file && !pending.retry) || offset != pending.next || crc != pending.crc) {
        return ZOIB_ESTALE;
    }
    if (length > pending.size - offset) {
        return ZOIB_EINVAL;
    }

    if (pending.retry) {
        if (offset < pending.prefix) {
            unsigned prefix = pending.prefix - offset;
            if (!equal(node_file(pending.retry) + offset, bytes, length < prefix ? length : prefix)) {
                return ZOIB_EINTEGRITY;
            }
        }
        pending.received_crc = fingerprint(pending.received_crc, bytes, length);
        pending.adler = offset ? zoib_package_platform.adler32(pending.adler, bytes, length)
                               : first_adler(bytes, length);
    } else {
        memcpy(pending.file + offset, bytes, length);
    }

    pending.next = offset + length;
    if (pending.next < pending.size) {
        out->action = ZOIB_INSTALL_MORE;
        return ZOIB_OK;
    }
    if (pending.retry) {
        if (pending.received_crc != crc ||
            pending.adler != zpk_word(node_file(pending.retry) + ZPK_SUM_OFFSET)) {
            return ZOIB_EINTEGRITY;
        }
        delivered(pending.retry, ZOIB_INSTALL_UNCHANGED, out);
        return ZOIB_OK;
    }

    struct zoib_package pkg;
    zoib_result rc = zoib_package_open(&pkg, pending.file, pending.size);
    if (rc != ZOIB_OK) {
        return rc;
    }
    uint32_t destination;
    enum zoib_stage1_error_stage failure_stage;
    return install(&pkg, &crc, ZOIB_BASE, &destination, &failure_stage, out);
}

static zoib_result write(uint32_t offset, const uint8_t *bytes, unsigned length, uint32_t crc,
                         struct zoib_delivery *out)
{
    if (busy) {
        return ZOIB_EBUSY;
    }
    busy = 1;
    if (!offset) {
        clear_pending();
    }
    zoib_result rc = receive(offset, bytes, length, crc, out);
    if (rc != ZOIB_OK || out->action != ZOIB_INSTALL_MORE) {
        clear_pending();
    }
    busy = 0;
    return rc;
}

static zoib_result read_active(uint32_t address, struct zoib_active *out)
{
    if (!address) {
        return ZOIB_ENOENT;
    }
    describe(node_at(address), out);
    return ZOIB_OK;
}

static uint32_t node_index(unsigned index)
{
    uint32_t address = head;
    while (address && index) {
        address = node_at(address)->next;
        --index;
    }
    return address;
}

static zoib_result active(unsigned index, struct zoib_active *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }

    return read_active(node_index(index), out);
}

static zoib_result metrics(unsigned index, struct zoib_metrics *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }

    uint32_t address = node_index(index);
    if (!address) {
        return ZOIB_ENOENT;
    }

    const struct zoib_node *node = node_at(address);
    const uint8_t *file = node_file(node);
    struct zpk_retained view;
    zpk_read_retained(file, &view);
    describe(node, &out->active);
    out->image = file + view.body_offset;
    out->table = view.nmetric ? (const struct zmetric *)(out->image + view.metrics) : 0;
    out->text = view.text_size;
    out->count = view.nmetric;
    return ZOIB_OK;
}

static zoib_result find(const struct zpk_name *name, struct zoib_active *out)
{
    if (!name || !out || !zpk_valid_name(name)) {
        return ZOIB_EINVAL;
    }

    return read_active(*find_link(name), out);
}

static zoib_result runtime_info(struct zoib_runtime_info *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }

    out->checksum = zoib_package_platform.adler32(1, (const uint8_t *)ZOIB_BASE,
                                                  (unsigned long)zoib_mutable - ZOIB_BASE);
    out->arena_start = (uint32_t)(address_t)zoib_load_base;
    out->arena_end = ZOIB_BASE;
    return ZOIB_OK;
}

struct zoib_runtime_exports zoib_exports ZOIB_EXPORTS = {
    .install = {
        .write = write,
        .active = active,
        .find = find,
        .runtime_info = runtime_info,
        .metrics = metrics,
    },
    .sched = {
        .now = zoib_clock_now,
        .arm_at = zoib_sched_arm_at,
        .cancel = zoib_sched_cancel,
    },
    .fs = {
        .list = zsd_fs_list,
        .open = zsd_fs_open,
        .read = zsd_fs_read,
        .write = zsd_fs_write,
        .close = zsd_fs_close,
        .poll = zsd_fs_poll,
    },
    .commit = { .defer = zoib_defer },
};
