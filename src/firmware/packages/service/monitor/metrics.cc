#include "monitor.h"
#include "zoia.h"
#include "zinstall.h"
#include "zmod.h"
#include "wire/metrics.h"
#include "wire/zbytes.h"
#include "wire/zlink.h"

ZOIB_ASSERT(ZMETRIC_SIZE == ZPK_METRIC && ZMETRIC_NAME_SIZE == ZPK_NAME_SIZE, metrics_record);
ZOIB_ASSERT(ZMET_LIST_HEADER + ZMET_LIST_MAX * ZMET_LIST_BYTES <= ZL_MAX_PAYLOAD &&
            ZMET_LIST_HEADER + (ZMET_LIST_MAX + 1) * ZMET_LIST_BYTES > ZL_MAX_PAYLOAD, metrics_list_page);
ZOIB_ASSERT(1 + ZMET_READ_MAX * ZMET_ENTRY_BYTES <= ZL_MAX_PAYLOAD &&
            1 + (ZMET_READ_MAX + 1) * ZMET_ENTRY_BYTES > ZL_MAX_PAYLOAD, metrics_read_page);

#define SDRAM_END   0x04000000u
#define LIST_LIMIT  1024u       /* guard against cyclic lists */
#define STATE_LIMIT 0xffffu     /* largest offset in instance state */

#ifdef ZOIB_HOST
/* Host pointers fall outside the pedal memory map. */
static int readable(const volatile void *p, unsigned n)
{
    (void)n;
    return p && !((uintptr_t)p & 3);
}
#else
static int inside(uint32_t a, unsigned n, uint32_t lo, uint32_t hi)
{
    return lo <= a && a <= hi && n <= hi - a;
}

/* Allow SDRAM, L1 data and scratchpad only. MMR reads can have side effects. */
static int readable(const volatile void *p, unsigned n)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    return !(a & 3) && (inside(a, n, 4, SDRAM_END) || inside(a, n, 0xff800000u, 0xff808000u) ||
                        inside(a, n, 0xff900000u, 0xff908000u) || inside(a, n, 0xffb00000u, 0xffb01000u));
}
#endif

static int code(const struct zoib_metrics *t, uintptr_t fn)
{
    return !(fn & 1) && fn - (uintptr_t)t->image < t->text;
}

/* An instance carries record m when its descriptor is a readable ZMOD spec
 * whose metric slice lies in the package table and holds m. */
static int bound(const struct zoib_metrics *t, const struct zmetric *m, const zinst_t *inst)
{
    const struct zmod *z = (const struct zmod *)inst->desc;
    if (!readable(z, sizeof *z)) {
        return 0;
    }
    uintptr_t at = (uintptr_t)z->metrics - (uintptr_t)t->table, first = at / sizeof *m;
    uintptr_t record = (uintptr_t)(m - t->table);
    return z->magic == ZMOD_MAGIC && !(at % sizeof *m) && first <= t->count &&
           z->nmetrics <= t->count - first && record - first < z->nmetrics;
}

static zoib_result by_name(const struct zpk_name *name, struct zoib_metrics *out)
{
    for (unsigned i = 0;; ++i) {
        zoib_result rv = zmon.install->metrics(i, out);
        if (rv != ZOIB_OK || zpk_same_name(&out->active.name, name)) {
            return rv;
        }
    }
}

static zoib_result list_records(uint8_t *payload, unsigned *reply_length)
{
    unsigned index = zget_le(payload + 2, 2);
    unsigned first = zget_le(payload + 4, 2);
    struct zoib_metrics t;
    zoib_result rv = zmon.install->metrics(index, &t);
    if (rv == ZOIB_ENOENT) {
        *reply_length = 0;
        return ZOIB_OK;
    }
    if (rv != ZOIB_OK) {
        return rv;
    }

    memcpy(payload, &t.active.name, ZPK_NAME_SIZE);
    zput_le(payload + ZPK_NAME_SIZE, t.count, 2);
    uint8_t *out = payload + ZMET_LIST_HEADER;
    for (unsigned i = first; i < t.count && i - first < ZMET_LIST_MAX; ++i) {
        const struct zmetric *m = &t.table[i];
        memcpy(out, m->name, ZMETRIC_NAME_SIZE);
        out[8] = m->format;
        out[9] = m->scope;
        out += ZMET_LIST_BYTES;
    }
    *reply_length = (unsigned)(out - payload);
    return ZOIB_OK;
}

static zoib_result package_value(const struct zoib_metrics *t, const struct zmetric *m, uint32_t *value)
{
    if ((MetricForm)m->form == MetricForm::Variable && readable(m->at.variable, 4)) {
        *value = *m->at.variable;
    } else if ((MetricForm)m->form == MetricForm::Function && code(t, (uintptr_t)m->at.function)) {
        *value = m->at.function();
    } else {
        return ZOIB_EBADMSG;
    }
    return ZOIB_OK;
}

static zoib_result instance_value(const struct zoib_metrics *t, const struct zmetric *m,
                                  zinst_t *inst, uint32_t *value)
{
    if ((MetricForm)m->form == MetricForm::Variable) {
        const uint8_t *state = (const uint8_t *)inst->state;
        if (!state || m->at.offset > STATE_LIMIT || !readable(state + m->at.offset, 4)) {
            return ZOIB_EBADMSG;
        }
        *value = *(const volatile uint32_t *)(state + m->at.offset);
    } else if ((MetricForm)m->form == MetricForm::Function && code(t, (uintptr_t)m->at.instance)) {
        *value = m->at.instance(inst);
    } else {
        return ZOIB_EBADMSG;
    }
    return ZOIB_OK;
}

static zoib_result check(const zlist_t *n, unsigned *steps)
{
    if (!n) {
        return ZOIB_OK;
    }
    if (++*steps > LIST_LIMIT) {
        return ZOIB_ELIMIT;
    }
    if (!readable(n, sizeof *n) || !readable(n->item, sizeof(zinst_t))) {
        return ZOIB_EBADMSG;
    }
    return ZOIB_OK;
}

/* Saved patches use grid order, not insertion order. */
static zoib_result module_index(const zinst_t *inst, unsigned *index)
{
    unsigned steps = 0, before = 0;
    for (const zlist_t *n = fw_modules();; n = n->next) {
        zoib_result rv = check(n, &steps);
        if (rv != ZOIB_OK) {
            return rv;
        }
        if (!n) {
            break;
        }
        const zinst_t *other = (const zinst_t *)n->item;
        before += other->page < inst->page || (other->page == inst->page && other->key < inst->key);
    }
    *index = before;
    return ZOIB_OK;
}

static zoib_result instances(const struct zoib_metrics *t, const struct zmetric *m, unsigned first,
                             uint8_t *payload, unsigned *reply_length)
{
    if (fw_load_state || fw_graph_busy()) {
        return ZOIB_EBUSY;
    }

    uint8_t *out = payload + 1;
    unsigned steps = 0, seen = 0, used = 0;
    for (const zlist_t *n = fw_modules(); used < ZMET_READ_MAX; n = n->next) {
        zoib_result rv = check(n, &steps);
        if (rv != ZOIB_OK) {
            return rv;
        }
        if (!n) {
            break;
        }
        zinst_t *inst = (zinst_t *)n->item;
        if (!bound(t, m, inst) || seen++ < first) {
            continue;
        }

        unsigned index;
        uint32_t value;
        rv = module_index(inst, &index);
        if (rv == ZOIB_OK) {
            rv = instance_value(t, m, inst, &value);
        }
        if (rv != ZOIB_OK) {
            return rv;
        }
        zput_le(out, index, 2);
        out[2] = inst->page;
        out[3] = inst->key;
        zput_le(out + 4, value, 4);
        out += ZMET_ENTRY_BYTES;
        ++used;
    }
    *reply_length = (unsigned)(out - payload);
    return ZOIB_OK;
}

static zoib_result read_values(uint8_t *payload, unsigned *reply_length)
{
    unsigned record = zget_le(payload + 10, 2);
    unsigned first = zget_le(payload + 12, 2);
    struct zoib_metrics t;
    zoib_result rv = by_name(zpk_name_at(payload + 2), &t);
    if (rv != ZOIB_OK) {
        return rv;
    }
    if (record >= t.count) {
        return ZOIB_ENOENT;
    }

    const struct zmetric *m = &t.table[record];
    if ((m->format & 15) != ZMET_VERSION) {
        return ZOIB_EVERSION;
    }
    payload[0] = m->format;
    if (m->scope == ZMET_INSTANCE) {
        return instances(&t, m, first, payload, reply_length);
    }
    if (m->scope != ZMET_PACKAGE || first) {
        return m->scope != ZMET_PACKAGE ? ZOIB_EBADMSG : ZOIB_EINVAL;
    }

    uint32_t value;
    rv = package_value(&t, m, &value);
    if (rv != ZOIB_OK) {
        return rv;
    }
    zput_le(payload + 1, value, 4);
    *reply_length = ZMET_PACKAGE_BYTES;
    return ZOIB_OK;
}

zoib_result zmet_command(uint8_t *payload, unsigned length, unsigned *reply_length)
{
    if (!length) {
        return ZOIB_EINVAL;
    }
    if (payload[0] != ZMET_PROTO) {
        return ZOIB_EVERSION;
    }
    if (length < 2) {
        return ZOIB_EINVAL;
    }

    unsigned args = length - 2;
    switch (payload[1]) {
    case ZMET_LIST:
        return args == ZMET_LIST_ARGS ? list_records(payload, reply_length) : ZOIB_EINVAL;
    case ZMET_READ:
        return args == ZMET_READ_ARGS ? read_values(payload, reply_length) : ZOIB_EINVAL;
    default:
        return ZOIB_ENOTSUP;
    }
}
