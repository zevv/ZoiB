/* A single descriptor starts DATA. A replacement must own the old slot. */

#include "zpackage.h"
#include "zmod_api.h"

extern const struct zmod zpk_descriptors[];

const struct zoib_ZMOD_v2 *import_module ZOIB_IMPORTS;

zoib_result zoib_init(const void *previous)
{
    return import_module->register_module(zpk_descriptors, (const struct zmod *)previous);
}


/* Instance callbacks */

int zmod_init(zinst_t *inst, const uint8_t *opts)
{
    return import_module->init(inst, opts);
}

void zmod_process(zinst_t *inst)
{
    import_module->process(inst);
}

void zmod_free(zinst_t *inst)
{
    import_module->free(inst);
}


/* Panel metadata */

const char *zmod_opt_name(const struct zmod *m, int i)
{
    return import_module->opt_name(m, i);
}

const char *zmod_opt_help(const struct zmod *m, int i)
{
    return import_module->opt_help(m, i);
}

const char *zmod_jack_help(const struct zmod *m, int i)
{
    return import_module->jack_help(m, i);
}

int zmod_opt_count(const struct zmod *m, int i)
{
    return import_module->opt_count(m, i);
}

const char *zmod_opt_value_name(const struct zmod *m, int i, int v)
{
    return import_module->opt_value_name(m, i, v);
}
