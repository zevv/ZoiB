/* Check the original Blackfin instructions before patching any hook site. */

#include "load.h"

uint32_t zoib_branch(Branch op, uint32_t address, uint32_t target)
{
    /* Signed 24-bit displacement in halfwords. Use the actual direction
     * so an address-space wrap cannot masquerade as a short jump. */
    uint32_t d = target - address;
    if ((op != Branch::Jump && op != Branch::Call) || (address & 3) || (target & 1) ||
        (target >= address ? d >= (1u << 24) : d < -(1u << 24))) {
        return 0;
    }

    return (d << 15) | (uint32_t)op | ((d >> 17) & 0xff);
}

zoib_hook::zoib_hook(const zoib_hooks &hooks, unsigned index)
{
    const uint8_t *r = hooks.records + index * ZPK_HOOK_SIZE;
    site = address = zpk_word(r);
    expected[0] = zpk_word(r + 4);
    unsigned value = zpk_word(r + 8);
    tag.value = zpk_word(r + 12);
    span = tag.half() ? 2 : tag.entry() ? 12 : 4;
#ifdef ZOIB_HOST
    if (tag.value == ZPK_POINTER) site = (address_t)hooks.host_callback;
    else if (hooks.host_code) site += (address_t)hooks.host_code;
#endif
    if (tag.literal()) {
        replacement = value;
        return;
    }
    uint32_t target = hooks.base + value;
    if (target < hooks.base) {
        replacement = 0;
    } else if (tag.value == ZPK_POINTER) {
        replacement = target;
    } else if (tag.value == ZPK_NO_TRAMP) {
        uint32_t callee = expected[0];
        expected[0] = callee >= ZPK_CODE_START && callee < ZPK_CODE_END ? zoib_branch(Branch::Call, address, callee) : 0;
        replacement = zoib_branch(Branch::Call, address, target);
    } else {
        if (tag.entry()) {
            expected[2] = expected[0];
            expected[0] = ZPK_ENTRY_OLD0;
            expected[1] = ZPK_ENTRY_OLD1;
        }
        replacement = zoib_branch(Branch::Jump, address, target);
    }
}

bool zoib_hook::valid(uint32_t previous_end) const
{
    if (address < previous_end || (address & (tag.half() ? 1 : 3)) || replacement == expected[0]) return false;
    if (tag.value == ZPK_POINTER) {
        // Data is not a general write range. Only the stock ISR slot.
        return address == FW_CALLBACK_SLOT && expected[0] == FW_CALLBACK_ORIG && replacement && !(replacement & 1);
    }
    if (address > ZPK_CODE_END - span) return false;
    if (tag.literal()) return !tag.half() || !((expected[0] | replacement) >> 16);
    return expected[0] && replacement;
}

bool zoib_hook::matches() const
{
    if (tag.half()) return *(volatile uint16_t *)site == expected[0];
    auto *p = (volatile uint32_t *)site;
    return p[0] == expected[0] && (!tag.entry() || (p[1] == expected[1] && p[2] == expected[2]));
}

zoib_result zoib_hooks_check(const zoib_hooks *hooks)
{
    if (!hooks || !hooks->count || !hooks->records) return ZOIB_EGUARD;
    uint32_t end = ZPK_CODE_START;
    for (unsigned i = 0; i < hooks->count; ++i) {
        zoib_hook h(*hooks, i);
        if (!h.valid(end) || !h.site || (h.tag.value != ZPK_TRY16 && !h.matches())) return ZOIB_EGUARD;
#ifdef ZOIB_HOST
        if (h.tag.conditional() && !hooks->host_commit) return ZOIB_EGUARD;
#endif
        end = h.address + h.span;
    }
    return ZOIB_OK;
}

zoib_result zoib_hooks_apply_locked(const zoib_hooks *hooks, void (*sync_code)(uint32_t, unsigned),
                                    zoib_result (*registration)())
{
    if (!sync_code || zoib_hooks_check(hooks) != ZOIB_OK) return ZOIB_EGUARD;
    if (registration) {
        zoib_result rv = registration();
        if (rv != ZOIB_OK) return (unsigned)rv <= ZOIB_RESULT_LAST ? rv : ZOIB_EINVAL;
    }

    // Immutable plan. No errors, allocation or rollback beyond this point.
    for (unsigned i = 0; i < hooks->count; ++i) {
        zoib_hook h(*hooks, i);
        if (h.tag.conditional()) {
#ifdef ZOIB_HOST
            auto *commit = hooks->host_commit;
#else
            auto *commit = (hook_commit *)(hooks->base + h.tag.predicate());
#endif
            if (!commit()) continue;
        }
        if (h.tag.half()) {
            if (h.tag.value == ZPK_TRY16 && !h.matches()) continue;
            *(volatile uint16_t *)h.site = h.replacement;
            sync_code(h.address, 2);
        } else {
            *(volatile uint32_t *)h.site = h.replacement;
            if (h.tag.value != ZPK_POINTER) sync_code(h.address, 4);
        }
    }
    return ZOIB_OK;
}
