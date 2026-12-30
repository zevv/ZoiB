/* Native ZOIA module API. Include with -DZOIB_HOST and -Iinclude -Ihost.
 * Single-threaded; strings from metadata are borrowed for the library's
 * lifetime. Instances are owned by the caller until zhost_destroy().
 * Output pointers are required and written only on ZOIB_OK. */
#ifndef ZHOST_H
#define ZHOST_H

#include <stddef.h>
#include "zoia.h"
#include "zoib_result.h"

#define ZHOST_API extern "C" __attribute__((visibility("default")))

ZHOST_API const char *zhost_error(zoib_result status);
ZHOST_API int zhost_block_size(void);
/* Enumerate the registered raw FIDs (0..255), omitting gaps. */
ZHOST_API zoib_result zhost_catalog_count(int *out);
ZHOST_API zoib_result zhost_fid_at(int index, int *out);  /* ascending FID */
ZHOST_API zoib_result zhost_module_info(int fid, const char **name, const char **help,
                                        int *category, int *nopts, int *njacks);
ZHOST_API zoib_result zhost_option_info(int fid, int index, const char **name, const char **help,
                                        int *count, int *def);
ZHOST_API zoib_result zhost_option_value_name(int fid, int index, int value, const char **name);
ZHOST_API zoib_result zhost_jack_info(int fid, int index, const char **name, const char **help,
                                      const char **direction, const char **kind, int *when, int *mask);

/* Positional overrides; -1 and trailing omitted entries retain defaults.
 * C tests can inspect the returned instance directly; never use it after
 * destroy. Native callbacks run synchronously. A guard-rejected process
 * does not advance module state and returns ZOIB_EINTEGRITY. */
ZHOST_API zoib_result zhost_create(int fid, const int *overrides, size_t count, zinst_t **out);
ZHOST_API void zhost_destroy(zinst_t *inst);
/* Advance the library's shared Transport block once before processing any
 * graph instances, including blocks skipping everyone. Does not route or
 * call modules. Ordinary modules do not require this call. */
ZHOST_API zoib_result zhost_time_begin_block(void);
ZHOST_API zoib_result zhost_process(zinst_t *inst);
ZHOST_API zoib_result zhost_has_jack(const zinst_t *inst, int index, int *out); /* 0 or 1 */

/* Reads copy values from either direction. Writes are input only; knob
 * access is limited to CV inputs. Audio count must equal zhost_block_size(). */
ZHOST_API zoib_result zhost_read_audio(const zinst_t *inst, int index, int32_t *samples, size_t count);
ZHOST_API zoib_result zhost_write_audio(zinst_t *inst, int index, const int32_t *samples, size_t count);
ZHOST_API zoib_result zhost_read_cv(const zinst_t *inst, int index, int32_t *value);
ZHOST_API zoib_result zhost_write_cv(zinst_t *inst, int index, int32_t value);
ZHOST_API zoib_result zhost_read_knob(const zinst_t *inst, int index, uint16_t *value);
ZHOST_API zoib_result zhost_write_knob(zinst_t *inst, int index, uint16_t value);

#endif
