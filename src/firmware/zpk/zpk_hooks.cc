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
        if (zpk_word(r + 8) >= text) {
            return ZOIB_EBADMSG;
        }

        struct zoib_hook h;
        zoib_hook_at(hooks, i, &h);
        uint32_t orig = zpk_word(r + 12);
        unsigned span = 4 * h.words;

        if (h.address < end || h.address > ZPK_CODE_END - span ||
            !h.expected[0] || !h.replacement || h.replacement == h.expected[0]) {
            return ZOIB_EBADMSG;
        }
        end = h.address + span;

        if (orig == ZPK_NO_TRAMP) {
            uint32_t expect = zpk_word(r + 4);
            if (expect < ZPK_CODE_START || expect >= ZPK_CODE_END) {
                return ZOIB_EBADMSG;
            }
        } else {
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
                unsigned other = p < r ? zpk_word(p + 12) : ZPK_NO_TRAMP;

                if ((orig <= entry && entry < limit) ||
                    (other < limit && (orig <= other || orig - other < ZPK_TRAMP_SIZE))) {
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
