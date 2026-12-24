/* Bind ZBASE's registries and export its package interfaces. */

#include "zbase_private.h"
#include "zpackage.h"

ZOIB_QUALITY(ZOIB_GOOD);

struct zreg zmod_registry;      /* zero-filled by the package loader */

zoib_result zoib_init(const void *previous)
{
    if (previous) {
        return ZOIB_ENOTSUP;
    }

    zoib_result rv = zbase_init(&zmod_registry);
    if (rv == ZOIB_OK && zmod_count()) {
        rv = ZOIB_EBUSY;
    }
    if (rv == ZOIB_OK) {
        rv = zbase_time_init();
    }
    return rv;
}

struct {
    struct zoib_ZMOD_v2 zmod;
    struct zoib_ZTIME_v2 time;
    struct zoib_ZLOOKUP_v3 lookup;
    struct zoib_ZCLOCK_v2 clock;
} zoib_exports ZOIB_EXPORTS = {
    .zmod = {
        .register_module = zmod_register,
        .init = zmod_init,
        .process = zmod_process,
        .free = zmod_free,
        .opt_name = zmod_opt_name,
        .opt_help = zmod_opt_help,
        .jack_help = zmod_jack_help,
        .opt_count = zmod_opt_count,
        .opt_value_name = zmod_opt_value_name,
    },
    .clock = { .read = zmod_clock_read, .master = zmod_clock_master },
    .lookup = {
        .lookup = zmod_lookup,
        .generation = zmod_generation,
    },
    .time = {
        .acquire = zmod_time_acquire,
        .release = zmod_time_release,
        .enter = zmod_time_enter,
        .publish = zmod_time_publish,
        .read = zmod_time_read,
    },
};
