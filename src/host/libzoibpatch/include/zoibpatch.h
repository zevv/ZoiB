/* libzoibpatch: module reference and a live view of the patch.
 *
 * Only poll and inventory reads talk to the box. Make changes with libzoib,
 * using the revision and raw values you saw. Poll again to see what took.
 * Nothing here sends an edit, guesses a module ID or retries a write.
 *
 * As in zoib.h, indices start at zero. Outputs are valid on success only.
 * Supply all pointers unless marked optional. */
#ifndef ZOIBPATCH_H
#define ZOIBPATCH_H
#include "zoib.h"
#include "zoibpatch_group.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Check both library versions before passing any records. */
#define ZOIBPATCH_ABI_VERSION 1u
ZOIB_API unsigned zoibpatch_abi_version(void);
struct zoibpatch_module;

/* Module reference
 * ======================================================================== */

/* Built in, not an inventory of the box. Options are in menu order.
 * labels has count entries, including the numeric choices of stock modules.
 * All reference data and strings live as long as the library. */
struct zoibpatch_option {
    const char *name;
    unsigned initial, count;
    const char *const *labels;
};
struct zoibpatch_type {
    uint16_t code;                      /* same code as struct zoib_type */
    const char *name, *help;            /* help may be NULL */
    unsigned count;
    const struct zoibpatch_option *options;
    enum zoibpatch_group group;
};

/* Catalogue returns an array of *count types. For a live type use match,
 * not a lookup by code. NULL means unknown or the descriptors disagree.
 * You can still use the ports and raw values reported by libzoib. */
ZOIB_API const struct zoibpatch_type *zoibpatch_catalogue(size_t *count);
ZOIB_API const struct zoibpatch_type *zoibpatch_reference(unsigned code);
ZOIB_API const struct zoibpatch_type *zoibpatch_match(const struct zoib_type *);
/* Existing instances can outlive a package replacement. Also check the
 * actual ports and options before interpreting a live module. */
ZOIB_API const struct zoibpatch_type *zoibpatch_match_module(const struct zoibpatch_module *,
                                                            const struct zoib_type *);

/* Module layout and knob values
 * ======================================================================== */

enum zoibpatch_unit {
    ZOIBPATCH_CV, ZOIBPATCH_PERCENT, ZOIBPATCH_HZ, ZOIBPATCH_KHZ, ZOIBPATCH_MIDI,
    ZOIBPATCH_BPM, ZOIBPATCH_MS, ZOIBPATCH_SECONDS, ZOIBPATCH_DB, ZOIBPATCH_Q,
    ZOIBPATCH_SEMITONES, ZOIBPATCH_CENTS, ZOIBPATCH_CHOICE
};
struct zoibpatch_unit_spec {
    enum zoibpatch_unit unit;
    const char *suffix;                 /* NULL for a choice */
    const char *hint;                   /* optional range for display */
};
struct zoibpatch_jack {
    const char *name;
    uint8_t index, input, audio;        /* index in the file, not the cell offset */
    uint16_t initial;                   /* raw default, CV inputs only */
    unsigned unit_count, choice_count;
    const struct zoibpatch_unit_spec *units; /* no units on audio jacks or outputs */
    const char *const *choices;         /* ZOIBPATCH_CHOICE takes a zero-based index */
    const struct zoibpatch_scale *scale; /* private, borrowed */
};
struct zoibpatch_layout {
    const struct zoibpatch_type *type;
    uint8_t options[ZOIB_OPTIONS];
    unsigned cells, jack_count;         /* no jacks still takes one cell */
    struct zoibpatch_jack jacks[128];   /* enabled jacks in cell order */
};

/* Supply all option values, or NULL for the defaults. ZOIB_EOPTIONS for
 * an invalid combination. A preview can be wider than a page. */
ZOIB_API zoib_result zoibpatch_preview(const struct zoibpatch_type *,
                                       const uint8_t options[ZOIB_OPTIONS],
                                       struct zoibpatch_layout *out);

/* Apply edit->mask and edit->options to an existing node, or to the
 * defaults if node is NULL. No placement, connection or resource checks. */
ZOIB_API zoib_result zoibpatch_preview_edit(const struct zoibpatch_type *, const struct zoib_node *,
                                            const struct zoib_edit *, struct zoibpatch_layout *out);

/* Resolve one live knob, not a cable. Supply its module and the type from
 * zoib_patch_types(). Check the type, options, file index and jack name.
 * Don't rely on the module name: the user can change it. If the type or
 * jack is unknown only CV and percent are available. In that case name
 * is NULL and initial is unknown. Pass NULL for a missing module or type. */
ZOIB_API zoib_result zoibpatch_resolve(const struct zoibpatch_module *, const struct zoib_type *,
                                       const struct zoib_parameter *, struct zoibpatch_jack *out);

/* Base knob only, without incoming CV. Supply a jack from preview or
 * resolve. ZOIB_ENOTSUP: no such conversion. ZOIB_EINVAL: value out of
 * range. Cable strengths use zoib.h directly. */
ZOIB_API zoib_result zoibpatch_encode(const struct zoibpatch_jack *, enum zoibpatch_unit,
                                      double value, uint16_t *raw);

/* Live patch
 * ======================================================================== */

/* A module owns its ports. Parameters are in zoib_patch_params() order.
 * A cable is a parameter too. Its value is the current target strength;
 * there's no second copy in a wire list. */
struct zoibpatch_module {
    struct zoib_node node;
    size_t jack_count;
    const struct zoib_jack *jacks;
};
struct zoibpatch_view {
    struct zoib_observation observed;
    size_t module_count, param_count;
    const struct zoibpatch_module *modules;
    const struct zoib_parameter *params;
};

/* Borrowed from the view. NULL if absent. Owner uses the first cell of
 * the module, not an arbitrary occupied cell; it ignores port.jack. */
ZOIB_API const struct zoibpatch_module *zoibpatch_find(const struct zoibpatch_view *, uint32_t id);
ZOIB_API const struct zoibpatch_module *zoibpatch_owner(const struct zoibpatch_view *, struct zoib_port);
ZOIB_API const struct zoib_jack *zoibpatch_jack_at(const struct zoibpatch_view *, struct zoib_port);
ZOIB_API const struct zoib_parameter *zoibpatch_parameter(const struct zoibpatch_view *, const struct zoib_address *);

/* In address order. NULL value removes the parameter at that address. */
struct zoibpatch_change {
    struct zoib_address address;
    const struct zoib_parameter *value;
};

/* Changes since the last successful poll. If reset, discard the old view
 * and use the whole new one. Otherwise remove modules first, then replace
 * or add by id. A changed module includes all its jacks. Display text
 * alone isn't a knob change. */
struct zoibpatch_changes {
    int reset, focus;
    size_t removed_module_count, module_count, param_count;
    const uint32_t *removed_modules;
    const struct zoibpatch_module *const *modules;
    const struct zoibpatch_change *params;
};

typedef struct zoibpatch_model zoibpatch_model;
/* Local. The model borrows the patch handle. Destroy it first. */
ZOIB_API zoib_result zoibpatch_create(zoib_patch *, zoibpatch_model **out);
ZOIB_API void zoibpatch_destroy(zoibpatch_model *);

/* Lazy session inventory. Each entry is reported by the pedal; reference
 * is NULL for an unknown or incompatible type. The snapshot is borrowed
 * until a reload or destroy. Reload after installing packages. Polling the
 * graph does not detect registry changes. A failed reload drops the cache. */
struct zoibpatch_available {
    struct zoib_type type;
    const struct zoibpatch_type *reference;
};
struct zoibpatch_inventory {
    size_t count;
    const struct zoibpatch_available *items;
};
enum zoibpatch_fetch { ZOIBPATCH_CACHED, ZOIBPATCH_RELOAD };
ZOIB_API zoib_result zoibpatch_inventory_read(zoibpatch_model *, enum zoibpatch_fetch,
                                              const struct zoibpatch_inventory **out);
ZOIB_API const struct zoibpatch_available *zoibpatch_lookup(const struct zoibpatch_inventory *, unsigned code);

/* Poll once. Fetch the graph and parameters only when needed. Set refresh
 * to ZOIBPATCH_REFRESH_VALUES to reread display text too. Changes may be
 * NULL. The view and everything it points to, including the data returned
 * in changes, are borrowed until the next poll or destroy.
 *
 * One graph revision throughout, not an atomic sample of all knobs. A turn
 * during a download prompts another parameter read on the next poll.
 * ZOIB_EBUSY: no stable patch. ZOIB_EREVISION: graph changed during the
 * download. Don't edit from the old view. The first successful poll, and
 * the first after any error, sets reset. */
enum zoibpatch_refresh { ZOIBPATCH_POLL, ZOIBPATCH_REFRESH_VALUES };
ZOIB_API zoib_result zoibpatch_poll(zoibpatch_model *, enum zoibpatch_refresh refresh,
                                    const struct zoibpatch_view **view,
                                    struct zoibpatch_changes *changes);

/* Placement
 * ======================================================================== */

/* Page 0..63, eight columns across then down. Zero means free, otherwise
 * the module ID. For a move omit the moving ID, otherwise pass zero.
 * ZOIB_EPLACEMENT for overlapping modules or one extending off the page. */
struct zoibpatch_grid { uint32_t cells[40]; };
ZOIB_API size_t zoibpatch_width(const struct zoibpatch_module *);
ZOIB_API zoib_result zoibpatch_grid_read(const struct zoibpatch_view *, unsigned page,
                                         uint32_t omit_id, struct zoibpatch_grid *out);

/* First contiguous run of cells. May wrap a row, never a page. Pass the
 * returned key and view->observed.revision to zoib_patch_edit().
 * ZOIB_EPLACEMENT if it won't fit. */
ZOIB_API zoib_result zoibpatch_place(const struct zoibpatch_grid *, unsigned cells, uint8_t *key);

#ifdef __cplusplus
}
#endif
#endif
