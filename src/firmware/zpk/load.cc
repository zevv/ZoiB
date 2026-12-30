/* ZPK loader: validate the full file before writing executable memory. */

#include "load.h"
#include "zpk/metadata.h"

static void put16(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static int overlap(address_t a, unsigned n, address_t b, unsigned m)
{
    return a <= b ? b - a < n : a - b < m;
}

static int fits(unsigned at, unsigned n, unsigned lo, unsigned hi)
{
    return lo <= at && at < hi && n <= hi - at;
}


void zpk_read_retained(const void *file, struct zpk_retained *out)
{
    const uint8_t *h = (const uint8_t *)file;
    out->name = zpk_name_at(h + ZPK_NAME_OFFSET);
    out->kind = zpk_kind_at(h + ZPK_KIND_OFFSET);
    out->interfaces = h + ZPK_CONTRACT_HEADER;
    out->image_size = zpk_word(h + ZPK_IMAGE_SIZE_OFFSET);
    out->checksum = zpk_word(h + ZPK_SUM_OFFSET);
    out->nhook = zpk_word(h + ZPK_NHOOK_OFFSET);
    out->init = zpk_word(h + ZPK_INIT_OFFSET);
    out->retire = zpk_word(h + ZPK_RETIRE_OFFSET);
    out->provides = zpk_u16(h + ZPK_PROVIDES_OFFSET);
    out->imports = zpk_u16(h + ZPK_REQUIRES_OFFSET);
    out->metrics = zpk_word(h + ZPK_METRICS_OFFSET);
    out->nmetric = zpk_word(h + ZPK_NMETRIC_OFFSET);

    /* The loader has already checked these extents and strict block order. */
    unsigned block_end = zpk_records_offset(out->provides + out->imports) +
                         zpk_word(h + ZPK_NBLOCK_OFFSET) * ZPK_RECORD;
    const uint8_t *first = h + block_end - zpk_word(h + ZPK_NBLOCK_OFFSET) * ZPK_RECORD;
    const uint8_t *last = h + block_end - ZPK_RECORD;
    out->body_offset = block_end + zpk_word(h + ZPK_NFIX_OFFSET) * ZPK_RECORD + out->nhook * ZPK_HOOK_SIZE;
    out->data_offset = zpk_word(last) == ZPK_DATA ? zpk_word(last + 4) : out->image_size;
    out->text_size = zpk_word(first) == ZPK_TEXT ? zpk_word(first + 8) : 0;
}

void zpk_retained_interface(const struct zpk_retained *view, unsigned index, struct zpk_interface *out)
{
    zpk_interface_at(view->interfaces, index, out);
}


/* Image validation and relocation */

static int valid_entry(unsigned at, unsigned text)
{
    return at == ~0u || (!(at & 1) && fits(at, 2, 0, text));
}

/* Export tables start at DATA. Sorted fixups must cover every word
 * exactly once, with targets in this package's executable block. The fixup
 * pass then requires all these sites to be file-backed. */
static int __attribute__((noinline)) valid_exports(const uint8_t *h, unsigned text,
                                                   unsigned data, unsigned imports,
                                                   const uint8_t *r, const uint8_t *end)
{
    unsigned slots = 0;
    unsigned capacity = (imports - data) / 4;
    unsigned provides = zpk_u16(h + ZPK_PROVIDES_OFFSET);

    for (unsigned i = 0; i < provides; ++i) {
        unsigned n = zpk_u16(h + ZPK_CONTRACT_HEADER + i * ZPK_INTERFACE_SIZE + ZPK_NAME_SIZE + 2);
        if (n > capacity - slots) {
            return 0;
        }
        slots += n;
    }

    for (; slots; --slots, data += 4) {
        while (r < end && zpk_word(r + 4) < data) {
            r += ZPK_RECORD;
        }

        if (r == end || zpk_word(r) != ZPK_ABS32 || zpk_word(r + 4) != data) {
            return 0;
        }

        unsigned target = zpk_word(r + 8);

        if ((target & 1) || !fits(target, 2, 0, text)) {
            return 0;
        }
    }

    return 1;
}

zoib_result zpk_load(const void *src, unsigned len, const uint8_t build_id[ZPK_BUILD_SIZE], void *dst,
                     unsigned capacity, uint32_t base, const struct zpk_platform *ops,
                     struct zpk_layout *layout)
{
    const uint8_t *h = (const uint8_t *)src;
    uint8_t *out = (uint8_t *)dst;

    if (!ops || !ops->adler32 || !ops->sync_code) {
        return ZOIB_EBADMSG;
    }

    struct zpk_geometry g;
    zoib_result rc = zpk_check_metadata(h, len, len, build_id, &g);
    if (rc != ZOIB_OK) {
        return rc;
    }

    unsigned size = g.image_size;
    unsigned nblock = zpk_word(h + ZPK_NBLOCK_OFFSET);
    unsigned nhook = zpk_word(h + ZPK_NHOOK_OFFSET);
    unsigned backed = len - g.body_offset;
    const uint8_t *body = h + g.body_offset;

    if (!out || size > capacity || (base & (ZPK_ALIGN - 1)) ||
        base > (uint32_t)-1 - capacity || (address_t)out > (address_t)-1 - capacity ||
        (out != body && overlap((address_t)h, len, (address_t)out, capacity))) {
        return ZOIB_ENOMEM;
    }
#ifndef ZOIB_HOST
    if ((address_t)out != base) {
        return ZOIB_ENOMEM;
    }
#endif

    /* The checksum excludes its own four bytes and covers only the file. */
    unsigned sum = ops->adler32(1, h, ZPK_SUM_OFFSET);
    sum = ops->adler32(sum, h + ZPK_SUM_OFFSET + 4, len - ZPK_SUM_OFFSET - 4);
    if (sum != zpk_word(h + ZPK_SUM_OFFSET)) {
        return ZOIB_EINTEGRITY;
    }

    const uint8_t *r = h + g.records_offset;

    /* TEXT must all be in the file. Missing bytes can only be in DATA or
     * the alignment padding immediately before it. */
    unsigned end = 0;
    unsigned text = 0;
    unsigned data = size;
    unsigned last_kind = 0;

    for (unsigned i = 0; i < nblock; ++i, r += ZPK_RECORD) {
        unsigned kind = zpk_word(r);
        unsigned at = zpk_word(r + 4);
        unsigned n = zpk_word(r + 8);

        if (!n || !fits(at, n, 0, size) || kind <= last_kind ||
            end > ~0u - (ZPK_ALIGN - 1) || at != ((end + (ZPK_ALIGN - 1)) & ~(ZPK_ALIGN - 1))) {
            return ZOIB_EBADMSG;
        }

        if (kind == ZPK_TEXT && !(n & 1) && n <= backed) {
            text = n;
        } else if (kind == ZPK_DATA) {
            data = at;
        } else {
            return ZOIB_EBADMSG;
        }

        for (unsigned p = end; p < at && p < backed; ++p) {
            if (body[p]) {
                return ZOIB_EBADMSG;
            }
        }

        end = at + n;
        last_kind = kind;
    }

    if (end != size) {
        return ZOIB_EBADMSG;
    }

    /* The final import words must be aligned, writable, and zero-filled.
     * Their size is bounded by the validated interface count. */
    unsigned import_bytes = 4 * zpk_u16(h + ZPK_REQUIRES_OFFSET);
    unsigned imports = size;
    if (import_bytes) {
        if (import_bytes > size - data) {
            return ZOIB_EBADMSG;
        }
        imports -= import_bytes;
        if ((imports & 3) || backed > imports) {
            return ZOIB_EBADMSG;
        }
    }

    unsigned metrics = zpk_word(h + ZPK_METRICS_OFFSET);
    unsigned nmetric = zpk_word(h + ZPK_NMETRIC_OFFSET);
    if (nmetric && (metrics < data || metrics > backed || nmetric > (backed - metrics) / ZPK_METRIC)) {
        return ZOIB_EBADMSG;
    }

    const uint8_t *fixups = r;
    const uint8_t *hooks = body - nhook * ZPK_HOOK_SIZE;

    if (!valid_entry(zpk_word(h + ZPK_INIT_OFFSET), text) ||
        !valid_entry(zpk_word(h + ZPK_RETIRE_OFFSET), text) ||
        !valid_exports(h, text, data, imports, fixups, hooks)) {
        return ZOIB_EBADMSG;
    }

    unsigned prev = 0;    /* end of the preceding fixup, including its opcode */

    for (; r != hooks; r += ZPK_RECORD) {
        unsigned fix = zpk_word(r);
        unsigned at = zpk_word(r + 4);
        unsigned target = zpk_word(r + 8);
        unsigned start = at;

        if (!fits(target, 1, 0, text) && !fits(target, 1, data, size)) {
            return ZOIB_EBADMSG;
        }

        /* Sites must be backed by the file, even when targets are in BSS. */
        if (fix == ZPK_ABS32) {
            if ((at & 3) || !fits(at, 4, data, backed) || zpk_word(body + at)) {
                return ZOIB_EBADMSG;
            }
        } else if (fix == ZPK_LUIMM16 || fix == ZPK_HUIMM16) {
            unsigned opcode = fix == ZPK_LUIMM16 ? 0xe100 : 0xe140;

            if (at < 2 || (at & 1) || !fits(at - 2, 4, 0, text) ||
                (zpk_u16(body + at - 2) & 0xffe0) != opcode || zpk_u16(body + at)) {
                return ZOIB_EBADMSG;
            }

            start = at - 2;
        } else {
            return ZOIB_EBADMSG;
        }

        if (start < prev) {
            return ZOIB_EBADMSG;
        }

        prev = start + 4;
    }

    const struct zoib_hooks hook_view = { .records = hooks, .base = base, .count = nhook };
    if (nhook) {
        rc = zpk_plan_hooks(fixups, &hook_view, text);
        if (rc != ZOIB_OK) {
            return rc;
        }
    }

    /* No writes, cache effects, or calls into the image until preflight ends. */
    if (out != body) {
        for (unsigned i = 0; i < backed; ++i) {
            out[i] = body[i];
        }
    }
    for (unsigned i = backed; i < size; ++i) {
        out[i] = 0;
    }

    for (r = fixups; r != hooks; r += ZPK_RECORD) {
        unsigned kind = zpk_word(r);
        uint8_t *p = out + zpk_word(r + 4);
        uint32_t value = base + zpk_word(r + 8);

        put16(p, kind == ZPK_HUIMM16 ? value >> 16 : value);
        if (kind == ZPK_ABS32) {
            put16(p + 2, value >> 16);
        }
    }

    ops->sync_code(base, size);
    if (layout) {
        layout->size = size;
        layout->text_size = text;
        layout->data_offset = data;
        layout->hooks = hook_view;
    }

    return ZOIB_OK;
}
