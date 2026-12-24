/* Package interfaces. Keep the table order stable; use the existing typed
 * declarations for both the implementation and the module-side calls. */
#ifndef ZMOD_API_H
#define ZMOD_API_H

#include "zoib_result.h"
#include "zmod.h"
#include "ztime.h"

/* A malformed descriptor returns ZOIB_EINVAL; an unavailable registry
 * returns ZOIB_EIO. Fresh registration requires an empty FID (ZOIB_EBUSY
 * otherwise); replacement requires the exact current owner (ZOIB_ESTALE
 * otherwise). Generation exhaustion returns ZOIB_ELIMIT. Failure leaves the
 * registry unchanged. Existing instances keep their original descriptor. */
zoib_result zmod_register(const struct zmod *module, const struct zmod *previous);

struct zoib_ZMOD_v2 {
    __typeof__(zmod_register) *register_module;
    __typeof__(zmod_init) *init;
    __typeof__(zmod_process) *process;
    __typeof__(zmod_free) *free;
    __typeof__(zmod_opt_name) *opt_name;
    __typeof__(zmod_opt_help) *opt_help;
    __typeof__(zmod_jack_help) *jack_help;
    __typeof__(zmod_opt_count) *opt_count;
    __typeof__(zmod_opt_value_name) *opt_value_name;
};

/* Resolve a raw FID. Returns ZOIB_EINVAL for an out-of-range FID or null out,
 * ZOIB_EIO if the registry is unavailable, or ZOIB_ENOENT for an empty slot.
 * On ZOIB_OK, writes the borrowed current descriptor to *out. Failure leaves
 * *out untouched. */
zoib_result zmod_lookup(unsigned fid, const struct zmod **out);

/* The generation starts at zero and advances once per successful register,
 * including replacement. Returns ZOIB_EINVAL for null out or ZOIB_EIO if
 * the registry is unavailable. On failure, *out is untouched. */
zoib_result zmod_generation(uint32_t *out);

struct zoib_ZLOOKUP_v3 {
    __typeof__(zmod_lookup) *lookup;
    __typeof__(zmod_generation) *generation;
};

struct zoib_ZCLOCK_v2 {
    __typeof__(zmod_clock_read) *read;
    __typeof__(zmod_clock_master) *master;
};

struct zoib_ZTIME_v2 {
    __typeof__(zmod_time_acquire) *acquire;
    __typeof__(zmod_time_release) *release;
    __typeof__(zmod_time_enter) *enter;
    __typeof__(zmod_time_publish) *publish;
    __typeof__(zmod_time_read) *read;
};

#endif
