#ifndef ZOIB_SD_H
#define ZOIB_SD_H

#include "zoib_result.h"

/* 5.41 boot only: call on the foreground boot stack (L1 SRAM), after
 * the stock mount and SD-ready check, with no concurrent SD users.
 * Return the exact length, 0 if absent, or a negative read error (including
 * searches needing >256 sectors in either directory). An I/O error may
 * leave partial bytes in dst; an absent file does not touch dst.
 */
/* Stage0 build reads only /zoib/boot.zbx. */
int zoib_sd_read(void *dst, unsigned capacity);

/* Stage1 uses exact 8.3 names; a valid single case-only VFAT slot is allowed
 * before the /ZOIB entry or an eligible package SFN. */
#define ZOIB_SD_NAME_BYTES 8

struct zoib_sd_file {
    unsigned char name[ZOIB_SD_NAME_BYTES]; /* ASCII basename, zero-padded */
    unsigned first_cluster, size;           /* locator on the current mount */
};

/* Visit eligible /ZOIB locators in directory order, including duplicates
 * and invalid locators for per-package handling. The locator is borrowed
 * only during the call; copy it to keep it for this boot/mount. The visitor
 * must not re-enter SD. Visit and out are required; context may be NULL.
 * On ZOIB_OK, *out receives the count (0 for absent/empty). Any error leaves
 * *out untouched; a non-OK visitor result aborts the scan and is returned
 * unchanged. */
typedef zoib_result (*zoib_sd_visit_fn)(void *context, const struct zoib_sd_file *file);
zoib_result zoib_sd_discover(zoib_sd_visit_fn visit, void *context, unsigned *out);

/* Both package reads return ZOIB_OK only after copying exactly the specified
 * bytes. A byte count above INT_MAX is ZOIB_EBADMSG; a wrapping destination
 * span is ZOIB_EINVAL. Validation errors leave dst untouched. An I/O error
 * may leave partial bytes in dst; consume nothing on error. */

/* Read length bytes (1..file->size), even if the total size exceeds INT_MAX.
 * Verifies the chain through the requested bytes before writing dst, without
 * checking a link after the last cluster needed. */
zoib_result zoib_sd_read_prefix(const struct zoib_sd_file *file, void *dst, unsigned length);

/* Read the whole file (1..capacity). Verifies the whole chain, including
 * its exact end, before writing dst. */
zoib_result zoib_sd_read_package(const struct zoib_sd_file *file, void *dst, unsigned capacity);

#endif
