/* Installation and retained-image access belong to the pedal runtime. */
#ifndef ZOIB_ZPK_LOAD_H
#define ZOIB_ZPK_LOAD_H

#include "hooks.h"
#include "zpk/zpk.h"
#include "fwlayout.h"

#define ZPK_TRAMP_SIZE  18

struct zpk_platform {
    uint32_t (*adler32)(uint32_t, const uint8_t *, unsigned);
    void (*sync_code)(uint32_t address, unsigned size);
    uint32_t (*irq_save)(void);
    void (*irq_restore)(uint32_t mask);
};

/* Trusted view of a successfully loaded file's unchanged prefix. The name
 * and kind point into the header. Interfaces point to the original wire
 * declarations, exports before imports. DATA is relative to the image base,
 * or equals image_size when absent. Metrics use the same image base. */
struct zpk_retained {
    const struct zpk_name *name;
    const struct zpk_kind *kind;
    const uint8_t *interfaces;
    unsigned body_offset, image_size, data_offset, checksum, nhook, init, retire, provides, requires;
    unsigned text_size, metrics, nmetric;
};

/* Neither reader checks its input. Outputs must be separate from the prefix
 * and index must be less than provides + requires. */
void zpk_read_retained(const void *file, struct zpk_retained *out);
void zpk_retained_interface(const struct zpk_retained *view, unsigned index, struct zpk_interface *out);

/* Validated layout, returned only on success. DATA extends from data_offset
 * to size (equal if absent), including any zero-filled suffix. Imports, if
 * present, occupy the last 4 * requires bytes of DATA. The hook view borrows
 * unmodified records from the source prefix through binding. */
struct zpk_layout {
    unsigned size, text_size, data_offset;
    struct zoib_hooks hooks;
};

/* Validated fixups precede the checked hook extent, then the backed TEXT.
 * The destination address span has already been checked. No live reads. */
zoib_result zpk_plan_hooks(const uint8_t *fixups, const struct zoib_hooks *hooks, unsigned text);

/* The destination span must fit the image and not wrap at base or dst.
 * It must be disjoint from the file or start exactly at its image body
 * (after the checked records). Any layout must be separate.
 * No writes on preflight error. Hook publication is separate. */
zoib_result zpk_load(const void *src, unsigned len, const uint8_t build_id[ZPK_BUILD_SIZE],
                     void *dst, unsigned capacity, uint32_t base,
                     const struct zpk_platform *platform, struct zpk_layout *layout);

#endif
