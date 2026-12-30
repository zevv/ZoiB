/* A single descriptor starts DATA. A replacement must own the old slot. */

#include "zpackage.h"
#include "zmod_api.h"

extern const struct zmod zpk_descriptors[];

const struct zoib_ZMOD_v2 *sd_module_zmod ZOIB_IMPORTS;

zoib_result zoib_init(const void *previous)
{
    return sd_module_zmod->register_module(zpk_descriptors, (const struct zmod *)previous);
}


/* Instance callbacks */

int zmod_init(zinst_t *inst, const uint8_t *opts)
{
    return sd_module_zmod->init(inst, opts);
}

void zmod_process(zinst_t *inst)
{
    sd_module_zmod->process(inst);
}

void zmod_free(zinst_t *inst)
{
    sd_module_zmod->free(inst);
}


/* Panel metadata */

const char *zmod_opt_name(const struct zmod *m, int i)
{
    return sd_module_zmod->opt_name(m, i);
}

const char *zmod_opt_help(const struct zmod *m, int i)
{
    return sd_module_zmod->opt_help(m, i);
}

const char *zmod_jack_help(const struct zmod *m, int i)
{
    return sd_module_zmod->jack_help(m, i);
}

int zmod_opt_count(const struct zmod *m, int i)
{
    return sd_module_zmod->opt_count(m, i);
}

const char *zmod_opt_value_name(const struct zmod *m, int i, int v)
{
    return sd_module_zmod->opt_value_name(m, i, v);
}
