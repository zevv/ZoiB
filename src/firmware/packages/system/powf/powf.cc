/*
 * This package keeps the last result of each powf call position in the
 * audio block. A call with the same two arguments as the call at the same
 * position of the block before returns the stored result.
 */

#include "zoia.h"
#include "zpackage.h"

ZOIB_QUALITY(Quality::Bad);

#define SLOTS 64

struct cache {
    uint32_t cursor, hits, misses, overflows, bypass, blocks;
    uint32_t slot[SLOTS][3]; /* x, y, result */
};
static struct cache cache;

/* Audio ISR only. Bypassed calls consume no slot; overflow means none left. */
ZMETRIC_VAR(blocks, cache.blocks);
ZMETRIC_VAR(hits, cache.hits);
ZMETRIC_VAR(misses, cache.misses);
ZMETRIC_VAR(overflow, cache.overflows);
ZMETRIC_VAR(bypass, cache.bypass);

/* Stock powf from its second word: the replaced LINK 0x30, then a jump
 * with R0, R1 and RETS as the caller left them. Bit patterns in and out. */
extern "C" uint32_t powf_stock(uint32_t x, uint32_t y);
#ifndef ZOIB_HOST
__asm__(".text\n\t.align 2\n\t.global _powf_stock\n\t.type _powf_stock,STT_FUNC\n"
        "_powf_stock:\n"
        "\tLINK 0x30;\n"
        "\tP1.L = _fw_powf_resume;\n"
        "\tP1.H = _fw_powf_resume;\n"
        "\tJUMP (P1);\n"
        "\t.size _powf_stock, .-_powf_stock\n");
#endif

/* Entered by JUMP.L from the entry of fw_powf. Only the audio interrupt
 * level uses a slot: IVG9 active and no higher level. Stock powf runs on a
 * miss, beyond the last slot, for y = +-0, x <= 0 and non-finite arguments.
 * A zero slot never hits, because x > 0. */
static uint32_t powf_entry(uint32_t x, uint32_t y)
{
    if ((fw_ipend & 0x3efu) != 0x200u) {
        return powf_stock(x, y);
    }
    if (!(y << 1) || y << 1 >= 0xff000000u || (int32_t)x <= 0 || x >= 0x7f800000u) {
        ++cache.bypass;
        return powf_stock(x, y);
    }
    uint32_t i = cache.cursor;
    if (i >= SLOTS) {
        ++cache.overflows;
        return powf_stock(x, y);
    }
    cache.cursor = i + 1;
    uint32_t *s = cache.slot[i];
    if (s[0] == x && s[1] == y) {
        ++cache.hits;
        return s[2];
    }
    ++cache.misses;
    uint32_t r = powf_stock(x, y);
    s[0] = x;
    s[1] = y;
    s[2] = r;
    return r;
}

/* Called by the audio ISR through fw_dsp_extra after the main callback.
 * Starts the next block at slot 0, then calls the old target. */
static void powf_block(void)
{
    cache.cursor = 0;
    ++cache.blocks;
    fw_dsp_twi_raise();
}

#ifndef ZOIB_HOST
ZHOOK_JUMP(fw_powf, powf_entry);
ZHOOK_POINTER(fw_dsp_extra, fw_dsp_twi_raise, powf_block);
#endif
