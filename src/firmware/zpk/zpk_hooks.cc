/*
 * ZPK hook preflight. Packages describe original sites and local TEXT
 * offsets. Validate the entire checked range without touching live code.
 */

#include "load.h"

static int trampoline(const uint8_t *p, uint32_t site)
{
    /* Load P2 with site+8, restore the two stack-limit loads, JUMP (P2). */
    const uint32_t resume = site + 8;
    return zpk_word(p) == ((resume << 16) | 0xe10a) &&
           zpk_word(p + 4) == ((resume & 0xffff0000) | 0xe14a) &&
           zpk_word(p + 8) == ZPK_ENTRY_OLD0 && zpk_word(p + 12) == ZPK_ENTRY_OLD1 &&
           p[16] == 0x52 && !p[17];
}

zoib_result zpk_plan_hooks(const uint8_t *fixups, const struct zoib_hooks *hooks, unsigned text)
{
    const uint8_t *r = hooks->records;
    const uint8_t *body = r + hooks->count * ZPK_HOOK_SIZE;
    uint32_t end = ZPK_CODE_START;

    for (unsigned i = 0; r != body; ++i, r += ZPK_HOOK_SIZE) {
        zoib_hook h(*hooks, i);
        if (!h.valid(end)) return ZOIB_EBADMSG;
        end = h.address + h.span;
        if (h.tag.literal()) continue;
        unsigned target = zpk_word(r + 8);
        if ((target & 1) || target >= text || text - target < 2) return ZOIB_EBADMSG;
        if (h.tag.conditional()) {
            unsigned commit = h.tag.predicate();
            if ((commit & 1) || commit >= text || text - commit < 2) return ZOIB_EBADMSG;
        }
        if (h.tag.entry()) {
            uint32_t orig = h.tag.value;
            /* P1 = [P1]; P2 = imm7 (X). Only the signed immediate varies. */
            if ((h.expected[2] & 0xfc07ffff) != 0x6802ac09 || (orig & 1) || orig > text ||
                text - orig < ZPK_TRAMP_SIZE || !trampoline(body + orig, h.address)) {
                return ZOIB_EBADMSG;
            }

            /* No handler may start inside a trampoline. No other trampoline
             * or relocation may rewrite any part of the verified sequence. */
            unsigned limit = orig + ZPK_TRAMP_SIZE;
            for (const uint8_t *p = hooks->records; p != body; p += ZPK_HOOK_SIZE) {
                unsigned entry = zpk_word(p + 8);
                hook_tag other{zpk_word(p + 12)};
                if (other.literal()) continue;
                if ((orig <= entry && entry < limit) ||
                    (other.conditional() && orig <= other.predicate() && other.predicate() < limit) ||
                    (p < r && other.entry() && other.value < limit && orig < other.value + ZPK_TRAMP_SIZE)) {
                    return ZOIB_EBADMSG;
                }
            }

            for (const uint8_t *f = fixups; f != hooks->records; f += ZPK_RECORD) {
                unsigned start = zpk_word(f + 4) - (zpk_word(f) == ZPK_ABS32 ? 0 : 2);

                if (start >= limit) {
                    break;
                }
                if (orig < start + 4) {
                    return ZOIB_EBADMSG;
                }
            }
        }
    }

    return ZOIB_OK;
}
