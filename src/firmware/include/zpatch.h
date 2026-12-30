/* PATCH v9. Main loop only. The caller owns a full aligned SD image. Only
 * the prefix image[0] words long travels on the wire. No slot operations. */
#ifndef ZPATCH_H
#define ZPATCH_H

#include "zoib_result.h"
#include "zoia.h"

#define ZPATCH_WORDS 8192u
#define ZPATCH_MIN 8u
#define ZPATCH_OPTIONS 8 /* option bytes in a module instance */

/* Locations, not handles. A knob has one endpoint; a cable is directed. */
struct zpatch_port { uint8_t page, key, jack; }; /* module key, file jack */
struct zpatch_address {
    int cable;
    struct zpatch_port first, second;
};
struct zpatch_change {
    unsigned value, expected, revision; /* zero revision: unguarded address */
    int conditional;
};
struct zpatch_label { const char *module, *jack; };
struct zpatch_param {
    struct zpatch_address address;
    unsigned value; /* base knob, or centidB + 10000 */
    struct zpatch_label first, second;
    char display[16]; /* stock knob-only formatter */
};

typedef zoib_result (*zpatch_visit)(const struct zpatch_param *, void *);

/* Type codes are stock IDs below ZPATCH_CUSTOM or ZPATCH_CUSTOM | raw FID.
 * Vendor ID 250 identifies custom modules only in saved records, not in this
 * catalog. Options follow menu order; jacks use file order. Visitor arguments
 * are borrowed. */
#define ZPATCH_CUSTOM 0x100u
#define ZPATCH_TYPE_LIMIT (2u * ZPATCH_CUSTOM)

struct zpatch_option {
    const char *name;
    unsigned count;
    const char *const *choices; /* named choices for ZMODs */
};
struct zpatch_type {
    uint16_t code;
    uint8_t count;
    const char *name;
    struct zpatch_option options[ZPATCH_OPTIONS];
};
typedef zoib_result (*zpatch_catalog)(const struct zpatch_type *, void *);
struct zpatch_node {
    unsigned id; /* instance lifetime, not a memory address or a file ID */
    uint16_t code;
    uint8_t page, key, color, options[ZPATCH_OPTIONS];
    const char *name;
};
struct zpatch_visitor {
    zoib_result (*node)(const struct zpatch_node *, void *);
    zoib_result (*jack)(uint8_t index, uint8_t dir, uint8_t type, const char *name, void *);
    zoib_result (*wire)(struct zpatch_port, struct zpatch_port, unsigned strength, void *);
};
enum zpatch_operation
#ifdef __cplusplus
    : unsigned /* Unknown wire codes must reach PATCH validation, as in C. */
#endif
    { ZPATCH_INSERT, ZPATCH_DELETE, ZPATCH_MOVE, ZPATCH_CONFIGURE, ZPATCH_CONNECT, ZPATCH_DISCONNECT };
struct zpatch_edit {
    unsigned revision; /* nonzero structural fingerprint */
    enum zpatch_operation op;
    struct zpatch_port first, second;
    uint16_t code; /* INSERT only */
    uint8_t mask, options[ZPATCH_OPTIONS]; /* mask selects options to change */
    uint8_t color; /* INSERT/CONFIGURE: 1..15, zero keeps panel/current colour */
    uint16_t strength; /* CONNECT: centidB + 10000, including zero */
};

struct zpatch_observation {
    unsigned revision, values, slot, page;
    int selected;
    struct zpatch_port focus;
    unsigned block_cycles; /* last completed audio block */
    uint16_t meter; /* grid peak in tenths of a percent; frozen off-grid */
};

struct zpatch_cv {
    int32_t signal; /* Q31; input sum before knob bias, or output */
    uint16_t knob; /* inputs only */
    uint8_t input;
};

struct zoib_PATCH_v9 {
    zoib_result (*capture)(unsigned *image);
    /* Record a guard at the start of reception. No lock during transfer. */
    zoib_result (*begin)(void);
    /* replace, status and edit require a non-null pending output. On ZOIB_OK,
     * *pending is 0 for done or 1 for pending; errors leave it untouched.
     * Keep a pending replacement's image untouched until terminal status.
     * Polling does not advance jobs. */
    zoib_result (*replace)(unsigned *image, unsigned words, int *pending);
    zoib_result (*status)(int *pending);
    /* Labels are borrowed until the next graph edit. Visitors must not
     * mutate the graph. A null change reads; compare and set is one call. */
    zoib_result (*params)(zpatch_visit, void *);
    zoib_result (*param)(const struct zpatch_address *, const struct zpatch_change *,
                         struct zpatch_param *);
    /* Requires a non-null generation output. Publishes the catalogue generation
     * sampled before traversal only on success. The visitor must not reenter
     * PATCH or mutate the registry. */
    zoib_result (*types)(zpatch_catalog, void *, uint32_t *generation);
    /* A null visitor only reads the revision. Poll status for pending edits. */
    zoib_result (*graph)(const struct zpatch_visitor *, void *, unsigned *revision);
    zoib_result (*edit)(const struct zpatch_edit *, int *pending);
    zoib_result (*observe)(struct zpatch_observation *);
    zoib_result (*cv)(struct zpatch_port, unsigned revision, struct zpatch_cv *);
};

#endif
