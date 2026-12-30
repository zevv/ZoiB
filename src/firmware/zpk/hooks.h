/* Runtime hooks on checked Blackfin sites. */
#ifndef ZOIB_HOOKS_H
#define ZOIB_HOOKS_H

#include "zpk/zpk.h"

typedef uintptr_t address_t;
using hook_commit = bool () noexcept;

/* The caller keeps the original records unchanged through publication. */
struct zoib_hooks {
    const uint8_t *records;
    uint32_t base;
    unsigned count;
#ifdef ZOIB_HOST
    volatile uint32_t *host_code; /* address A at [A / 4] */
    volatile uint32_t *host_callback;
    hook_commit *host_commit;
#endif
};

/* The last word either selects a fixed form or carries a TEXT offset. */
struct hook_tag {
    uint32_t value;
    bool entry() const { return value < ZPK_JUMP_IF; }
    bool conditional() const { return !entry() && value < ZPK_TRY16; }
    unsigned predicate() const { return value - ZPK_JUMP_IF; }
    bool half() const { return value == ZPK_WORD16 || value == ZPK_TRY16; }
    bool literal() const { return half() || value == ZPK_WORD32; }
};

/* Decode without live reads. TEXT bounds and trampoline integrity are
 * checked at load, guards are checked again immediately before commit. */
struct zoib_hook {
    hook_tag tag;
    uint32_t address;
    address_t site;
    uint32_t expected[3];
    uint32_t replacement;
    unsigned span;       /* ENTRY guards 12 bytes but replaces only 4 */

    zoib_hook(const zoib_hooks &hooks, unsigned index);
    bool valid(uint32_t previous_end) const;
    bool matches() const;
};

enum zoib_branch { ZOIB_JUMP = 0xe200, ZOIB_CALL = 0xe300 };
uint32_t zoib_branch(enum zoib_branch op, uint32_t address, uint32_t target);
zoib_result zoib_hooks_check(const zoib_hooks *hooks);
/* Caller holds the IRQ mask through publication. No refusal is possible
 * after the first commit predicate or store. */
zoib_result zoib_hooks_apply_locked(const zoib_hooks *hooks, void (*sync_code)(uint32_t, unsigned),
                                    zoib_result (*registration)() = nullptr);

#endif
