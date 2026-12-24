/* Runtime hooks on aligned Blackfin instructions, from checked ZPK records. */
#ifndef ZOIB_HOOKS_H
#define ZOIB_HOOKS_H

#include "zoib_result.h"
#include "zint.h"

/* Native pointers need not fit in a Blackfin address or an unsigned long. */
typedef uintptr_t address_t;

/* The caller keeps the original records unchanged through publication. */
struct zoib_hooks {
    const uint8_t *records;
    uint32_t base;
    unsigned count;
#ifdef ZOIB_HOST
    volatile uint32_t *host_code; /* optional backing: address A at [A / 4] */
#endif
};

struct zoib_hook {
    uint32_t address;
    volatile uint32_t *site;  /* maps address; separate only for native tests */
    uint32_t expected[3];
    unsigned words;          /* guard the whole span, replace only word zero */
    uint32_t replacement;
};

/* Zero means the destination is not directly encodable. */
enum zoib_branch { ZOIB_JUMP = 0xe200, ZOIB_CALL = 0xe300 };
uint32_t zoib_branch(enum zoib_branch op, uint32_t address, uint32_t target);

/* Decode one record within a checked extent. No live code is read. */
void zoib_hook_at(const struct zoib_hooks *hooks, unsigned index, struct zoib_hook *out);

/* Check the live guards of a structurally checked, nonempty view. The
 * caller owns the IRQ mask so interface publication can commit in the same
 * section. Both return ZOIB_EGUARD on refusal. apply_locked requires a
 * sync callback and rechecks all guards before making any store. */
zoib_result zoib_hooks_check(const struct zoib_hooks *hooks);
zoib_result zoib_hooks_apply_locked(const struct zoib_hooks *hooks,
                                    void (*sync_code)(uint32_t, unsigned));

#endif
