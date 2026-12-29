#include "internal.h"
#include "wire/metrics.h"
#include "zpk/zpk.h"
#include <ctype.h>
#include <stdio.h>

ZOIB_ASSERT(ZOIB_METRIC_UINT32 == ZMET_UINT32, metric_type);

static zoib_result metrics_request(zoib_session *s, unsigned op, const void *args,
                                   unsigned size, struct reply *out)
{
    return request(s, ZMET_SERVICE, ZMET_PROTO, op, args, size, out);
}

/* A C identifier of 1..8 characters, zero padded; zpk_valid_name is upper case. */
static int valid_name(const uint8_t *p)
{
    unsigned n = 0;
    while (n < ZPK_NAME_SIZE && (isalnum(p[n]) || p[n] == '_') && p[n] < 128) {
        ++n;
    }
    for (unsigned i = n; i < ZPK_NAME_SIZE; ++i) {
        if (p[i]) {
            return 0;
        }
    }
    return n > 0;
}

static void to_text(zoib_string *out, const uint8_t *p)
{
    memset(out->text, 0, sizeof out->text);
    memcpy(out->text, p, ZPK_NAME_SIZE);
}

static int selected(const char *filter, const struct zoib_metric *m)
{
    if (!filter || !*filter) {
        return 1;
    }
    char full[2 * ZPK_NAME_SIZE + 2];
    snprintf(full, sizeof full, "%.8s.%.8s", m->package.text, m->name.text);
    for (const char *p = full; *p; ++p) {
        size_t i = 0;
        while (filter[i] && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)filter[i])) {
            ++i;
        }
        if (!filter[i]) {
            return 1;
        }
    }
    return 0;
}

static void decode(struct zoib_metric *m, uint32_t raw)
{
    m->raw = raw;
    snprintf(m->value.text, sizeof m->value.text, m->type == ZOIB_METRIC_UINT32 ? "%u" : "0x%08x",
             (unsigned)raw);
}

/* m holds the package, name, type and scope; the reply fills the rest. */
static zoib_result read_record(zoib_session *s, const uint8_t *package, unsigned index, unsigned format,
                               struct zoib_metric *m, zoib_metric_fn visit, void *context)
{
    uint8_t args[ZMET_READ_ARGS];
    memcpy(args, package, ZPK_NAME_SIZE);
    put16(args + 8, index);
    for (unsigned first = 0;;) {
        struct reply r;
        put16(args + 10, first);
        zoib_result rv = metrics_request(s, ZMET_READ, args, sizeof args, &r);
        if (rv != ZOIB_OK) {
            return rv;
        }
        if (!r.size || r.data[0] != format) {
            return ZOIB_EBADMSG;
        }
        if (!m->instance) {
            if (r.size != ZMET_PACKAGE_BYTES) {
                return ZOIB_EBADMSG;
            }
            decode(m, get32(r.data + 1));
            return visit(context, m);
        }
        unsigned count = (r.size - 1) / ZMET_ENTRY_BYTES;
        if ((r.size - 1) % ZMET_ENTRY_BYTES || count > ZMET_READ_MAX || first + count > 0xffff) {
            return ZOIB_EBADMSG;
        }
        for (unsigned i = 0; i < count; ++i) {
            const uint8_t *e = r.data + 1 + i * ZMET_ENTRY_BYTES;
            m->module = get16(e);
            m->page = e[2];
            m->cell = e[3];
            decode(m, get32(e + 4));
            rv = visit(context, m);
            if (rv != ZOIB_OK) {
                return rv;
            }
        }
        if (count < ZMET_READ_MAX) {
            return ZOIB_OK;
        }
        first += count;
    }
}

static zoib_result read_package(zoib_session *s, unsigned index, const char *filter,
                                zoib_metric_fn visit, void *context, int *end)
{
    uint8_t package[ZPK_NAME_SIZE];
    unsigned first = 0, count = 0;
    do {
        uint8_t args[ZMET_LIST_ARGS];
        struct reply r;
        put16(args, index);
        put16(args + 2, first);
        zoib_result rv = metrics_request(s, ZMET_LIST, args, sizeof args, &r);
        if (rv != ZOIB_OK) {
            return rv;
        }
        if (!r.size && !first) {
            *end = 1;
            return ZOIB_OK;
        }
        if (r.size < ZMET_LIST_HEADER || (r.size - ZMET_LIST_HEADER) % ZMET_LIST_BYTES ||
            !zpk_valid_name(zpk_name_at(r.data))) {
            return ZOIB_EBADMSG;
        }
        if (!first) {
            memcpy(package, r.data, sizeof package);
            count = get16(r.data + ZPK_NAME_SIZE);
        } else if (memcmp(package, r.data, sizeof package) || get16(r.data + ZPK_NAME_SIZE) != count) {
            return ZOIB_EBADMSG;
        }
        unsigned n = (r.size - ZMET_LIST_HEADER) / ZMET_LIST_BYTES;
        if (n > ZMET_LIST_MAX || n > count - first || (!n && first < count)) {
            return ZOIB_EBADMSG;
        }
        /* Each READ reuses the reply buffer. */
        uint8_t page[ZMET_LIST_MAX * ZMET_LIST_BYTES];
        memcpy(page, r.data + ZMET_LIST_HEADER, n * ZMET_LIST_BYTES);
        for (unsigned i = 0; i < n; ++i) {
            const uint8_t *p = page + i * ZMET_LIST_BYTES;
            unsigned format = p[8], scope = p[9];
            if (!valid_name(p) || (scope != ZMET_PACKAGE && scope != ZMET_INSTANCE)) {
                return ZOIB_EBADMSG;
            }
            struct zoib_metric m = { .type = format >> 4, .instance = scope == ZMET_INSTANCE };
            to_text(&m.package, package);
            to_text(&m.name, p);
            if ((format & 15) != ZMET_VERSION || !selected(filter, &m)) {
                continue;
            }
            rv = read_record(s, package, first + i, format, &m, visit, context);
            if (rv != ZOIB_OK) {
                return rv;
            }
        }
        first += n;
    } while (first < count);
    return ZOIB_OK;
}

zoib_result zoib_metrics(zoib_session *s, const char *filter, zoib_metric_fn visit, void *context)
{
    if (!s || !visit) {
        return ZOIB_EINVAL;
    }
    int end = 0;
    for (unsigned index = 0; index <= 0xffff && !end; ++index) {
        zoib_result rv = read_package(s, index, filter, visit, context, &end);
        if (rv != ZOIB_OK) {
            return rv;
        }
    }
    return end ? ZOIB_OK : ZOIB_ELIMIT;
}
