/* Check the original Blackfin instructions before patching any hook site. */

#include "load.h"

uint32_t zoib_branch(enum zoib_branch op, uint32_t address, uint32_t target)
{
    /* Signed 24-bit displacement in halfwords. Use the actual direction
     * so an address-space wrap cannot masquerade as a short jump. */
    uint32_t d = target - address;
    if ((op != ZOIB_JUMP && op != ZOIB_CALL) || (address & 3) || (target & 1) ||
        (target >= address ? d >= (1u << 24) : d < -(1u << 24))) {
        return 0;
    }

    return (d << 15) | op | ((d >> 17) & 0xff);
}

void zoib_hook_at(const struct zoib_hooks *hooks, unsigned index, struct zoib_hook *out)
{
    const uint8_t *r = hooks->records + index * ZPK_HOOK_SIZE;
    uint32_t address = zpk_word(r);
    uint32_t expected = zpk_word(r + 4);
    uint32_t target = hooks->base + zpk_word(r + 8);
    int entry = zpk_word(r + 12) != ZPK_NO_TRAMP;

    address_t site = address;
#ifdef ZOIB_HOST
    if (hooks->host_code) {
        site = (address_t)hooks->host_code + (address & ~3u);
    }
#endif
    out->address = address;
    out->site = (volatile uint32_t *)site;
    enum zoib_branch op;
    if (entry) {
        op = ZOIB_JUMP;
        out->words = 3;
        out->expected[0] = ZPK_ENTRY_OLD0;
    } else {
        op = ZOIB_CALL;
        out->words = 1;
        expected = zoib_branch(op, address, expected);
        out->expected[0] = expected;
    }
    out->expected[1] = ZPK_ENTRY_OLD1;
    out->expected[2] = expected;
    out->replacement = target < hooks->base ? 0 : zoib_branch(op, address, target);
}

zoib_result zoib_hooks_check(const struct zoib_hooks *hooks)
{
    if (!hooks || !hooks->count || !hooks->records) {
        return ZOIB_EGUARD;
    }

    uint32_t end = ZPK_CODE_START;
    for (unsigned i = 0; i < hooks->count; ++i) {
        struct zoib_hook h;
        zoib_hook_at(hooks, i, &h);
        unsigned span = 4 * h.words;

        if (h.address < end || h.address > ZPK_CODE_END - span ||
            !h.expected[0] || !h.replacement || h.replacement == h.expected[0]) {
            return ZOIB_EGUARD;
        }
        end = h.address + span;

        if (h.site[0] != h.expected[0] ||
            (h.words == 3 && (h.site[1] != h.expected[1] || h.site[2] != h.expected[2]))) {
            return ZOIB_EGUARD;
        }
    }

    return ZOIB_OK;
}

zoib_result zoib_hooks_apply_locked(const struct zoib_hooks *hooks,
                                    void (*sync_code)(uint32_t, unsigned))
{
    if (!sync_code) {
        return ZOIB_EGUARD;
    }
    zoib_result rv = zoib_hooks_check(hooks);
    if (rv != ZOIB_OK) {
        return rv;
    }

    const unsigned count = hooks->count;
    unsigned i = 0;
    do {
        struct zoib_hook h;
        zoib_hook_at(hooks, i, &h);
        h.site[0] = h.replacement;
    } while (++i != count);

    const uint8_t *r = hooks->records;
    do {
        sync_code(zpk_word(r), 4);
        r += ZPK_HOOK_SIZE;
    } while (--i);

    return ZOIB_OK;
}
