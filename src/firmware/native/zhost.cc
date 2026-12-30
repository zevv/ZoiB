/* Native module host — expose the same descriptors and callbacks as the pedal. */

#include <limits.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "zhost.h"
#include "zoia.h"
#include "../packages/system/zbase/zbase_private.h"

extern const struct zmod __start_zmods[] __attribute__((weak, visibility("hidden")));
extern const struct zmod __stop_zmods[] __attribute__((weak, visibility("hidden")));

static struct zreg registry;

/* Registry loading is one-shot. Preserve its diagnostic for zhost_error. */
static char registry_error[192] = "invalid module registration record";

const char *zhost_error(zoib_result status)
{
    switch (status) {
    case ZOIB_OK:
        return "ok";
    case ZOIB_EINVAL:
        return "module function id is out of range, or invalid index, option, argument or audio block size";
    case ZOIB_ENOMEM:
        return "out of memory";
    case ZOIB_EIO:
        return "unexpected descriptor or jack count after module init, "
               "or native registry/Transport operation failed";
    case ZOIB_EBUSY:
        return "duplicate module function id in registry or registry already bound";
    case ZOIB_ENOENT:
        return "unregistered function id or jack is absent";
    case ZOIB_ENOTSUP:
        return "Transport modules require an explicitly driven native graph";
    case ZOIB_EBADMSG:
        return registry_error;
    case ZOIB_EINTEGRITY:
        return "module process guard rejected the block";
    case ZOIB_ELIMIT:
        return "module registry generation exhausted";
    case ZOIB_EWIRING:
        return "jack has the wrong direction or type";
    default:
        return "unknown host error";
    }
}


/* Descriptor validation and registration */

static bool __attribute__((format(printf, 2, 3)))
invalid(const struct zmod *m, const char *format, ...)
{
    char detail[128];
    va_list ap;

    va_start(ap, format);
    vsnprintf(detail, sizeof detail, format, ap);
    va_end(ap);

    const char *name = m->vdesc.name;

    if (!name || strlen(name) > 32) {
        name = "?";
    }

    snprintf(registry_error, sizeof registry_error, "module %u (%.32s): %s", m->fid, name,
             detail);

    return false;
}

static bool blank(const char *text)
{
    return !text || !text[strspn(text, " \t\r\n\v\f")];
}

static bool valid_record(const struct zmod *m)
{
    const zdesc_t *d = &m->vdesc;

    if (m->nopts > ZMOD_MAX_OPTS) {
        return invalid(m, "at most %d options allowed", ZMOD_MAX_OPTS);
    }
    if (m->magic != ZMOD_MAGIC || d->id != ZMOD_VENDOR_ID || d->nopts != m->nopts ||
        m->njacks > INT_MAX || d->init != zmod_init || d->process != zmod_process ||
        d->cb[5] != (void *)zmod_free || !d->opt_name || !d->opt_help || !d->opt_count ||
        !d->opt_value_name || !d->jack_help || (m->nopts && !m->opts) ||
        (m->njacks && !m->jacks)) {
        return false;
    }
    if (!m->callbacks.process) {
        return invalid(m, "missing module process callback");
    }
    if (blank(d->name)) {
        return invalid(m, "missing module name");
    }
    if (d->category > (int)ModuleCategory::Effect) {
        return invalid(m, "invalid module category");
    }

    for (unsigned i = 0; i < m->nopts; ++i) {
        const struct zmod_opt *o = &m->opts[i];

        if (blank(o->name)) {
            return invalid(m, "missing option[%u].name", i);
        }
        if (!o->nvalues || o->nvalues > ZMOD_MAX_VALUES) {
            return invalid(m, "option[%u] needs 1..%d values", i, ZMOD_MAX_VALUES);
        }
        if (o->def >= o->nvalues) {
            return invalid(m, "option[%u].def %d outside 0..%d", i, o->def, o->nvalues - 1);
        }

        for (unsigned v = 0; v < o->nvalues; ++v) {
            if (blank(o->values[v])) {
                return invalid(m, "missing option[%u].values[%u]", i, v);
            }
        }
    }

    for (unsigned i = 0; i < m->njacks; ++i) {
        const struct zmod_jackdef *j = &m->jacks[i];

        if (blank(j->name)) {
            return invalid(m, "missing jack[%u].name", i);
        }
        if ((j->dir != ZJACK_IN && j->dir != ZJACK_OUT) ||
            (j->type != ZJACK_CV && j->type != ZJACK_AUDIO)) {
            return invalid(m, "jack[%u] has invalid direction or type", i);
        }
        if (!j->mask && j->when) {
            return invalid(m, "jack[%u].when set without a mask", i);
        }
        if (j->mask && j->when >= m->nopts) {
            return invalid(m, "jack[%u].when refers to missing option[%d]", i, j->when);
        }
        if (j->mask && (j->mask >> m->opts[j->when].nvalues)) {
            return invalid(m, "jack[%u].mask %#x selects undeclared option[%d] values", i,
                           (unsigned)j->mask, j->when);
        }
    }

    return true;
}

static zoib_result load_registry(void)
{
    uintptr_t start = (uintptr_t)__start_zmods;
    uintptr_t stop = (uintptr_t)__stop_zmods;

    if (stop < start || (stop - start) % sizeof(struct zmod)) {
        return ZOIB_EBADMSG;
    }

    size_t n = (stop - start) / sizeof(struct zmod);
    zoib_result status = zbase_init(&registry);

    if (status != ZOIB_OK) {
        return status;
    }
    if (zmod_count() != 0) {
        return ZOIB_EBADMSG;
    }

    for (size_t i = 0; i < n; ++i) {
        const struct zmod *m = &__start_zmods[i];

        if (!valid_record(m)) {
            return ZOIB_EBADMSG;
        }
        if (m->fid > ZMOD_MAX_FID) {
            return ZOIB_EINVAL;
        }
        status = zmod_register(m, nullptr);
        if (status != ZOIB_OK) {
            return status;
        }
    }

    return zbase_time_init();
}

static zoib_result registry_ready(void)
{
    static bool loaded;
    static zoib_result status;

    if (!loaded) {
        status = load_registry();
        loaded = true;
    }

    return status;
}


/* Module catalog */

int zhost_block_size(void)
{
    return ZOIA_BLOCK;
}

zoib_result zhost_catalog_count(int *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }

    zoib_result status = registry_ready();

    if (status != ZOIB_OK) {
        return status;
    }

    *out = zmod_count();
    return ZOIB_OK;
}

zoib_result zhost_fid_at(int index, int *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }

    zoib_result status = registry_ready();

    if (status != ZOIB_OK) {
        return status;
    }

    const struct zmod *m = zmod_nth(index);

    if (!m) {
        return ZOIB_EINVAL;
    }

    *out = (int)m->fid;
    return ZOIB_OK;
}

static zoib_result module(int fid, const struct zmod **out)
{
    zoib_result status = registry_ready();

    if (status != ZOIB_OK) {
        return status;
    }
    if (fid < 0) {
        return ZOIB_EINVAL;
    }

    return zmod_lookup((unsigned)fid, out);
}

zoib_result zhost_module_info(int fid, const char **name, const char **help, int *category,
                              int *nopts, int *njacks)
{
    const struct zmod *m;
    zoib_result status = module(fid, &m);

    if (status != ZOIB_OK) {
        return status;
    }
    if (!name || !help || !category || !nopts || !njacks) {
        return ZOIB_EINVAL;
    }

    *name = m->vdesc.name;
    *help = m->vdesc.help;
    *category = m->vdesc.category;
    *nopts = m->vdesc.nopts;
    *njacks = (int)m->njacks;
    return ZOIB_OK;
}

zoib_result zhost_option_info(int fid, int index, const char **name, const char **help,
                              int *count, int *def)
{
    const struct zmod *m;
    zoib_result status = module(fid, &m);

    if (status != ZOIB_OK) {
        return status;
    }
    if (index < 0 || (unsigned)index >= m->nopts || !name || !help || !count || !def) {
        return ZOIB_EINVAL;
    }

    *name = m->vdesc.opt_name(index);
    *help = m->vdesc.opt_help(index);
    *count = m->vdesc.opt_count(index);
    *def = m->opts[index].def;
    return ZOIB_OK;
}

zoib_result zhost_option_value_name(int fid, int index, int value, const char **name)
{
    const struct zmod *m;
    zoib_result status = module(fid, &m);

    if (status != ZOIB_OK) {
        return status;
    }
    if (index < 0 || (unsigned)index >= m->nopts || !name || value < 0 ||
        value >= m->vdesc.opt_count(index)) {
        return ZOIB_EINVAL;
    }

    *name = m->vdesc.opt_value_name(0, index, value);
    return ZOIB_OK;
}

zoib_result zhost_jack_info(int fid, int index, const char **name, const char **help,
                            const char **direction, const char **kind, int *when, int *mask)
{
    const struct zmod *m;
    zoib_result status = module(fid, &m);

    if (status != ZOIB_OK) {
        return status;
    }
    if (index < 0 || (unsigned)index >= m->njacks || !name || !help || !direction || !kind ||
        !when || !mask) {
        return ZOIB_EINVAL;
    }

    const struct zmod_jackdef *j = &m->jacks[index];

    *name = j->name;
    *help = m->vdesc.jack_help(index);
    *direction = j->dir == ZJACK_IN ? "in" : "out";
    *kind = j->type == ZJACK_AUDIO ? "audio" : "cv";
    *when = j->when;
    *mask = j->mask;
    return ZOIB_OK;
}


/* Instance lifecycle */

zoib_result zhost_create(int fid, const int *overrides, size_t count, zinst_t **out)
{
    const struct zmod *m;
    uint8_t opts[ZOIA_NOPTS];

    if (!out) {
        return ZOIB_EINVAL;
    }

    zoib_result status = module(fid, &m);

    if (status != ZOIB_OK) {
        return status;
    }
    if (count > m->nopts || (count && !overrides)) {
        return ZOIB_EINVAL;
    }

    zmod_defaults(m, opts);

    for (size_t i = 0; i < count; ++i) {
        int v = overrides[i];

        if (v == -1) {
            continue;
        }
        if (v < 0 || v >= m->vdesc.opt_count((int)i)) {
            return ZOIB_EINVAL;
        }

        opts[i] = (uint8_t)v;
    }

    zinst_t *inst = (zinst_t *)fw_alloc(ZALLOC_FAST, sizeof *inst);

    inst->desc = zmod_proxy_desc();
    if (inst->desc->init(inst, opts) != (int)m->njacks || inst->desc != &m->vdesc ||
        fw_list_count(inst->jacks) != (int)m->njacks) {
        zhost_destroy(inst);
        return ZOIB_EIO;
    }

    *out = inst;
    return ZOIB_OK;
}

void zhost_destroy(zinst_t *inst)
{
    zlist_t *node;

    if (!inst) {
        return;
    }

    /* fw_inst_free (0x3fe20): all jacks, the list nodes, descriptor free
     * hook, then the allocations owned by the instance itself. */
    for (node = inst->jacks; node; node = node->next) {
        fw_jack_free((zjack_t *)node->item);
    }

    while ((node = inst->jacks)) {
        inst->jacks = node->next;
        fw_free(node);
    }

    if (inst->desc && inst->desc->cb[5]) {
        ((void (*)(zinst_t *))inst->desc->cb[5])(inst);
    }

    fw_free(inst->state);
    fw_free(inst->name);
    fw_free(inst);
}

zoib_result zhost_time_begin_block(void)
{
    zoib_result status = registry_ready();

    if (status != ZOIB_OK) {
        return status;
    }

    return zbase_time_begin_block();
}

zoib_result zhost_process(zinst_t *inst)
{
    if (!inst || !inst->desc || !inst->desc->process) {
        return ZOIB_EINVAL;
    }

    uint32_t bad = zmod_bad_blocks;

    inst->desc->process(inst);
    return zmod_bad_blocks != bad ? ZOIB_EINTEGRITY : ZOIB_OK;
}


/* Jack access */

static zoib_result jack_at(const zinst_t *inst, int index, zjack_t **out)
{
    const zlist_t *node;

    if (!inst || !inst->desc || index < 0 ||
        (unsigned)index >= ((const struct zmod *)inst->desc)->njacks) {
        return ZOIB_EINVAL;
    }

    for (node = inst->jacks; node && index > 0; --index) {
        node = node->next;
    }

    if (!node) {
        return ZOIB_EINVAL;
    }

    *out = (zjack_t *)node->item;
    return ZOIB_OK;
}

zoib_result zhost_has_jack(const zinst_t *inst, int index, int *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }

    zjack_t *j;
    zoib_result status = jack_at(inst, index, &j);

    if (status != ZOIB_OK) {
        return status;
    }

    *out = j != nullptr;
    return ZOIB_OK;
}

static zoib_result signal_jack(const zinst_t *inst, int index, int kind, bool input, zjack_t **out)
{
    zjack_t *j;
    zoib_result status = jack_at(inst, index, &j);

    if (status != ZOIB_OK) {
        return status;
    }
    if (!j) {
        return ZOIB_ENOENT;
    }
    if (j->type != kind || (input && j->dir != ZJACK_IN)) {
        return ZOIB_EWIRING;
    }

    *out = j;
    return ZOIB_OK;
}

zoib_result zhost_read_audio(const zinst_t *inst, int index, int32_t *samples, size_t count)
{
    zjack_t *j;
    zoib_result status = signal_jack(inst, index, ZJACK_AUDIO, false, &j);

    if (status != ZOIB_OK) {
        return status;
    }
    if (!samples || count != ZOIA_BLOCK || !j->buf) {
        return ZOIB_EINVAL;
    }

    memcpy(samples, j->buf, ZOIA_BLOCK * sizeof *samples);
    return ZOIB_OK;
}

zoib_result zhost_write_audio(zinst_t *inst, int index, const int32_t *samples, size_t count)
{
    zjack_t *j;
    zoib_result status = signal_jack(inst, index, ZJACK_AUDIO, true, &j);

    if (status != ZOIB_OK) {
        return status;
    }
    if (!samples || count != ZOIA_BLOCK || !j->buf) {
        return ZOIB_EINVAL;
    }

    memcpy(j->buf, samples, ZOIA_BLOCK * sizeof *samples);
    return ZOIB_OK;
}

zoib_result zhost_read_cv(const zinst_t *inst, int index, int32_t *value)
{
    zjack_t *j;
    zoib_result status = signal_jack(inst, index, ZJACK_CV, false, &j);

    if (status != ZOIB_OK) {
        return status;
    }
    if (!value) {
        return ZOIB_EINVAL;
    }

    *value = j->cv;
    return ZOIB_OK;
}

zoib_result zhost_write_cv(zinst_t *inst, int index, int32_t value)
{
    zjack_t *j;
    zoib_result status = signal_jack(inst, index, ZJACK_CV, true, &j);

    if (status == ZOIB_OK) {
        j->cv = value;
    }

    return status;
}

zoib_result zhost_read_knob(const zinst_t *inst, int index, uint16_t *value)
{
    zjack_t *j;
    zoib_result status = signal_jack(inst, index, ZJACK_CV, true, &j);

    if (status != ZOIB_OK) {
        return status;
    }
    if (!value) {
        return ZOIB_EINVAL;
    }

    *value = j->knob;
    return ZOIB_OK;
}

zoib_result zhost_write_knob(zinst_t *inst, int index, uint16_t value)
{
    zjack_t *j;
    zoib_result status = signal_jack(inst, index, ZJACK_CV, true, &j);

    if (status == ZOIB_OK) {
        j->knob = value;
    }

    return status;
}
