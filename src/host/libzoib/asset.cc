/* One compile entry for SD assets. Local and pure: no session, no I/O. */
#include "asset.h"
#include "../records.hh"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const asset_compiler *find(const zoib_asset &asset)
{
    // A C caller may pass a value outside the C++ enum's range.
    unsigned code;
    static_assert(sizeof asset == sizeof code);
    memcpy(&code, &asset, sizeof code);
    switch (code) {
    case ZOIB_ASSET_IR: return &ir_compiler;
    case ZOIB_ASSET_NAM: return &nam_compiler;
    default: return nullptr;
    }
}

const struct zoib_asset_kind *zoib_asset_kind(enum zoib_asset asset)
{
    const struct asset_compiler *c = find(asset);
    return c ? &c->kind : nullptr;
}

/* Lines joined by newlines. Out of memory sets failed and drops the rest.
 * log is the first member: line() casts it back to the builder. */
struct builder {
    asset_log log;
    zoib::storage<char> text;
    size_t length = 0, capacity = 0;
    unsigned warnings = 0, errors = 0;
    bool failed = false;
};

static void line(struct asset_log *log, AssetLine kind, const char *format, va_list args)
{
    auto *b = (builder *)log;
    if (b->failed) return;
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    if (n < 0 || b->length > SIZE_MAX - (size_t)n - 2) {
        b->failed = true;
        return;
    }
    size_t need = b->length + (b->length > 0) + (size_t)n + 1;
    if (need > b->capacity) {
        size_t capacity = need > 2 * b->capacity ? need : 2 * b->capacity;
        auto text = zoib::allocate<char>(capacity);
        if (!text) {
            b->failed = true;
            return;
        }
        if (b->length) memcpy(text.get(), b->text.get(), b->length);
        b->text = std::move(text);
        b->capacity = capacity;
    }
    if (b->length > 0) b->text[b->length++] = '\n';
    if (vsnprintf(b->text.get() + b->length, (size_t)n + 1, format, args) != n) {
        b->failed = true;
        return;
    }
    b->length += (size_t)n;
    b->warnings += kind == AssetLine::Warning;
    b->errors += kind == AssetLine::Error;
}

/* Fill values from the settings and the fallbacks. */
static zoib_result settle(const struct zoib_asset_option *options, const struct zoib_setting *settings,
                          unsigned count, double *values, struct asset_log *log)
{
    unsigned n = 0;
    for (; options[n].name; ++n) values[n] = options[n].fallback;
    for (unsigned i = 0; i < count; ++i) {
        const char *name = settings[i].name;
        double v = settings[i].value;
        unsigned k = 0;
        while (k < n && !(name && !strcmp(name, options[k].name))) ++k;
        if (k == n) {
            asset_line(log, AssetLine::Error, "unknown option %s", name ? name : "(null)");
            return ZOIB_EINVAL;
        }
        if (!(v >= options[k].lo && v <= options[k].hi)) {
            asset_line(log, AssetLine::Error, "option %s: %g outside %g..%g", name, v, options[k].lo,
                       options[k].hi);
            return ZOIB_EINVAL;
        }
        values[k] = v;
    }
    return ZOIB_OK;
}

static zoib_result run(const struct asset_compiler *c, const struct zoib_blob *src,
                       const struct zoib_setting *settings, unsigned count, asset_log *log,
                       zoib::storage<uint8_t> *out, size_t *size)
{
    if (!src || (!src->bytes && src->size) || (!settings && count)) return ZOIB_EINVAL;
    if (src->size > c->kind.input_limit) return ZOIB_ELIMIT;
    unsigned n = 0;
    while (c->kind.options[n].name) ++n;
    auto values = zoib::allocate<double>(n ? n : 1);
    if (!values) return ZOIB_ENOMEM;
    zoib_result rc = settle(c->kind.options, settings, count, values.get(), log);
    if (rc != ZOIB_OK) return rc;
    *out = zoib::allocate<uint8_t>(c->output_limit);
    return *out ? c->compile(src, values.get(), out->get(), size, log) : ZOIB_ENOMEM;
}

struct zoib_compiled *zoib_compile(enum zoib_asset asset, const struct zoib_blob *src,
                                   const struct zoib_setting *settings, unsigned count)
{
    auto result = zoib::zeroed<zoib_compiled>(1);
    if (!result) return nullptr;
    auto &r = result[0];
    builder b{{line}};
    const auto *c = find(asset);
    zoib::storage<uint8_t> out;
    size_t size = 0;
    r.status = c ? run(c, src, settings, count, &b.log, &out, &size) : ZOIB_EINVAL;
    if (b.failed) return nullptr;
    if (!b.text) b.text = zoib::zeroed<char>(1);
    if (!b.text) return nullptr;
    if (r.status == ZOIB_OK) {
        // Shrinking is optional. On failure publish the original allocation.
        uint8_t *bytes = out.release();
        uint8_t *fit = (uint8_t *)realloc(bytes, size ? size : 1);
        r.output = { fit ? fit : bytes, size };
    }
    r.log = b.text.release();
    r.warnings = b.warnings;
    r.errors = b.errors;
    return result.release();
}

void zoib_compiled_free(struct zoib_compiled *r)
{
    if (!r) return;
    free((void *)r->output.bytes);
    free((void *)r->log);
    free(r);
}
