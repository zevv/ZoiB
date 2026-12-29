/* INSTALL v5. One foreground producer at a time; delivery is not reentrant.
 * Only committed images enter the inventory. */
#ifndef ZINSTALL_H
#define ZINSTALL_H
#include "zoia.h"
#include "zoib_result.h"
#include "zpk/zpk.h"
#include "zpackage.h"

struct zoib_active {
    struct zpk_name name;
    struct zpk_kind kind;
    uint32_t base, size;             /* RAM extent, including BSS */
    uint32_t checksum, crc;          /* Original file Adler and CRC32 */
};
ZOIB_ASSERT(sizeof(struct zoib_active) == 32, zoib_active_size);

enum zoib_install_action {
    ZOIB_INSTALL_MORE = 0,
    ZOIB_INSTALL_LOADED = 1,
    ZOIB_INSTALL_REPLACED = 2,
    ZOIB_INSTALL_UNCHANGED = 3,
};

struct zoib_delivery {
    enum zoib_install_action action;
    struct zoib_active active;
};

struct zoib_runtime_info {
    uint32_t checksum;               /* Adler-32 of the immutable resident */
    uint32_t arena_start, arena_end; /* Fixed half-open bounds of the linked arena */
};
ZOIB_ASSERT(sizeof(struct zoib_runtime_info) == 12, zoib_runtime_info_size);

/* The loader checks table bounds, not record contents. Validate each
 * target before use. TEXT spans image[0..text). */
struct zoib_metrics {
    struct zoib_active active;
    const uint8_t *image;
    const struct zmetric *table;
    uint32_t text, count;
};

struct zoib_INSTALL_v5 {
    /* Offset zero starts a new file, otherwise continue at the exact next
     * offset with the same original whole-file CRC. Nonempty bytes are
     * disjoint from installer storage and borrowed only for this call.
     * out is required and untouched on refusal; on MORE only action is
     * valid, and on completion both action and active are valid. */
    zoib_result (*write)(uint32_t offset, const uint8_t *bytes, unsigned length,
                         uint32_t crc, struct zoib_delivery *out);
    /* Zero-based index or exact canonical padded name. ENOENT for absence,
     * EINVAL for invalid arguments. Write one record only on success. */
    zoib_result (*active)(unsigned index, struct zoib_active *out);
    zoib_result (*find)(const struct zpk_name *name, struct zoib_active *out);
    /* EINVAL for null output. On success, report fixed identity and bounds,
     * independent of placement and temporary capacity limits. */
    zoib_result (*runtime_info)(struct zoib_runtime_info *out);
    /* Same index and errors as active(). An empty table is a success. */
    zoib_result (*metrics)(unsigned index, struct zoib_metrics *out);
};
#endif
