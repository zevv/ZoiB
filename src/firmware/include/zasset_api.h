/* ASSET: the file option of a module instance, owned by ZBASE.
 *
 * A module binds each instance to one file type at init. ZBASE then owns
 * option 0 of that instance: the picker screen, the directory scan, the
 * label and the stored reference. The reference is the saveable data of
 * the instance (descriptor cb[6]), ZASSET_RECORD_SIZE bytes in the patch
 * record; its format is private to ZBASE. The option bytes stay as they
 * are. The module reads the file itself: name() gives a name that
 * SDFS.open accepts.
 *
 * Foreground only. One picker at a time. The binding ends when ZBASE frees
 * the instance (zmod_free); an open picker then calls nothing of the
 * instance or its module, but still completes through the stock done(). */
#ifndef ZASSET_API_H
#define ZASSET_API_H

#include "ztypes.h"
#include "zoib_result.h"

/* Bytes of the stored reference of every bound instance: the module's
 * struct zmod.private_size (ZASSET_REGISTER). */
#define ZASSET_RECORD_SIZE 68

/* Notices built from the fields: "Max 128 <plural>." and "No <suffix> in
 * /ZOIB.". */
struct zasset_type {
    const char *title;          /* list title, 1..15 characters: "IR" */
    const char *suffix;         /* with the dot, 1..4 characters: ".ZIR" */
    const char *def;            /* the file of the empty reference: "ROOM.ZIR" */
    const char *plural;         /* 1..15 characters: "IRs" */
    int (*busy)(void);          /* nonzero: the module's reader holds the card */
};

typedef void (*zasset_done)(const uint8_t *opts);  /* stock Edit Module completion */
typedef void (*zasset_changed)(zinst_t *inst);

/* A new binding refers to the default file. Rebinding replaces the type
 * and callback and keeps the reference. The type must stay valid while
 * the instance is bound. ZOIB_EINVAL for a missing or oversized field,
 * ZOIB_ENOMEM if ZBASE cannot store the binding. */
zoib_result zasset_bind(zinst_t *inst, const struct zasset_type *type, zasset_changed changed);

/* Descriptor cb[0], cb[1], cb[6] and the option label
 * (ZMOD_REGISTER_EDITOR). The module converts the label's int instance
 * argument to the pointer. pick stores the file and calls changed after a
 * push on a file; done always gets the unchanged options.
 * codec is the stock saveable-data callback: save != 0 allocates
 * ZASSET_RECORD_SIZE bytes (the stock caller frees them), save == 0 reads
 * *size bytes at *buf and calls changed. ZBASE also runs codec for a load
 * through the proxy descriptor. */
int zasset_special(zinst_t *inst, int index);
void zasset_pick(zinst_t *inst, int index, zasset_done done);
const char *zasset_label(const zinst_t *inst, int index, int value);
void zasset_codec(zinst_t *inst, void **buf, unsigned *size, int save);

/* The current file of a bound instance, NUL-terminated. size at least
 * ZSD_FS_NAME_SIZE (zfs.h). ZOIB_ENOENT if unbound, ZOIB_EOPTIONS for an
 * invalid stored reference, ZOIB_EINVAL for a short buffer. out is
 * written only on success. */
zoib_result zasset_name(const zinst_t *inst, char *out, unsigned size);

/* Nonzero while a picker is open. A reader must not start a new file then:
 * the scan holds the card. */
int zasset_browsing(void);

struct zoib_ASSET_v2 {
    __typeof__(zasset_bind) *bind;
    __typeof__(zasset_special) *special;
    __typeof__(zasset_pick) *pick;
    __typeof__(zasset_label) *label;
    __typeof__(zasset_codec) *codec;
    __typeof__(zasset_name) *name;
    __typeof__(zasset_browsing) *browsing;
};

#endif
