/* Bind ZBASE's registries and export its package interfaces. */

#include "zbase_private.h"
#include "zasset_api.h"
#include "zhistory.h"
#include "zfs.h"
#include "zpackage.h"
#include "zsched.h"

ZOIB_QUALITY(Quality::Good);

struct zreg zmod_registry;      /* zero-filled by the package loader */
const struct zoib_SCHED_v1 *zasset_sched ZOIB_IMPORTS;
const struct zoib_SDFS_v2 *zasset_fs ZOIB_IMPORTS;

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

struct zbase_exports {
    struct zoib_ZMOD_v2 zmod;
    struct zoib_ZTIME_v2 time;
    struct zoib_ZLOOKUP_v3 lookup;
    struct zoib_ZCLOCK_v2 clock;
    struct zoib_ASSET_v2 asset;
    struct zoib_ZHISTORY_v2 history;
};
zbase_exports zoib_exports ZOIB_EXPORTS = {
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
    .time = {
        .acquire = zmod_time_acquire,
        .release = zmod_time_release,
        .enter = zmod_time_enter,
        .publish = zmod_time_publish,
        .read = zmod_time_read,
    },
    .lookup = {
        .lookup = zmod_lookup,
        .generation = zmod_generation,
    },
    .clock = { .read = zmod_clock_read, .master = zmod_clock_master },
    .asset = {
        .bind = zasset_bind,
        .special = zasset_special,
        .pick = zasset_pick,
        .label = zasset_label,
        .codec = zasset_codec,
        .name = zasset_name,
        .browsing = zasset_browsing,
    },
    .history = {
        .attach = zhistory_attach,
        .detach = zhistory_detach,
        .publish = zhistory_publish,
        .read = zhistory_read,
    },
};
