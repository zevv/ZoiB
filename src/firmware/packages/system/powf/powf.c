/*
 * This package keeps the last result of each powf call position in the
 * audio block. A call with the same two arguments as the call at the same
 * position of the block before returns the stored result.
 */

#include "zoia.h"
#include "zmon.h"
#include "zpackage.h"
#include "wire/powf.h"
#include "wire/zbytes.h"
#include "wire/zlink.h"

ZOIB_QUALITY(ZOIB_UGLY);

#define SLOTS 64
#define LINK_30 0x000ce800u /* bytes 00 e8 0c 00: LINK 0x30 */

ZOIB_ASSERT(ZPOWF_REPLY <= ZL_MAX_PAYLOAD, powf_stats_fit);

const struct zoib_MIDI_v2 *powf_midi ZOIB_IMPORTS;

struct cache {
    uint32_t cursor, hits, misses, overflows, bypass, blocks;
    uint32_t slot[SLOTS][3]; /* x, y, result */
};
static struct cache cache;
static void (*powf_next)(void);

/* Stock powf from its second word: the replaced LINK 0x30, then a jump
 * with R0, R1 and RETS as the caller left them. Bit patterns in and out. */
uint32_t powf_stock(uint32_t x, uint32_t y);
#ifndef ZOIB_HOST
__asm__(".text\n\t.align 2\n\t.global _powf_stock\n\t.type _powf_stock,STT_FUNC\n"
        "_powf_stock:\n"
        "\tLINK 0x30;\n"
        "\tP1.L = _fw_powf + 4;\n"
        "\tP1.H = _fw_powf + 4;\n"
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
    powf_next();
}

#ifdef ZOIB_HOST
/* The host test runs single-threaded. */
static uint32_t irq_off(void)
{
    return 0;
}

static void irq_on(uint32_t mask)
{
    (void)mask;
}
#else
static uint32_t irq_off(void)
{
    uint32_t mask;
    __asm__ volatile("cli %0;" : "=d"(mask) : : "memory");
    return mask;
}

static void irq_on(uint32_t mask)
{
    __asm__ volatile("ssync; sti %0;" : : "d"(mask) : "memory");
}

/* Call after a store to SDRAM code, with interrupts off. */
static void sync_code(uint32_t addr)
{
    __asm__ volatile("ssync; flush [%0]; ssync; iflush [%0]; ssync; csync;" : : "a"(addr & ~31u) : "memory");
}

static uint32_t jump_l(uint32_t site, uint32_t target)
{
    uint32_t d = target - site;
    if ((target & 1) || (target >= site ? d >= (1u << 24) : d < -(1u << 24))) {
        return 0;
    }
    return (d << 15) | 0xe200u | ((d >> 17) & 0xffu);
}
#endif

static zoib_result powf_request(uint8_t *p, unsigned length, unsigned *reply_length)
{
    if (length != 1 || p[0] != ZPOWF_STATS) {
        return length ? ZOIB_ENOTSUP : ZOIB_EINVAL;
    }
    uint32_t mask = irq_off();
    uint32_t v[] = { cache.blocks, cache.hits, cache.misses, cache.overflows, cache.bypass };
    irq_on(mask);

    uint8_t *q = p;
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; ++i) {
        q = zput_le(q, v[i], 4);
    }
    *reply_length = q - p;
    return ZOIB_OK;
}

#ifndef ZOIB_HOST
zoib_result zoib_init(const void *previous)
{
    if (previous) {
        return ZOIB_ENOTSUP;
    }
    uint32_t site = (uint32_t)fw_powf;
    volatile uint32_t *entry = (volatile uint32_t *)site;
    uint32_t branch = jump_l(site, (uint32_t)powf_entry);
    if (!branch) {
        return ZOIB_EINVAL;
    }

    uint32_t mask = irq_off();
    int stock = *entry == LINK_30 && fw_dsp_extra == fw_dsp_twi_raise;
    irq_on(mask);
    if (!stock) {
        return ZOIB_EGUARD;
    }
    zoib_result rv = powf_midi->subscribe(ZPOWF_SERVICE, powf_request);
    if (rv != ZOIB_OK) {
        return rv;
    }

    /* The cursor reset goes in first, so the first hooked call finds it. */
    mask = irq_off();
    powf_next = fw_dsp_twi_raise;
    fw_dsp_extra = powf_block;
    *entry = branch;
    sync_code(site);
    irq_on(mask);
    return ZOIB_OK;
}
#endif
