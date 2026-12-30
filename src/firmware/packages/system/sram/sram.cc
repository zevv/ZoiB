/*
 * This package adds two seemingly unused L1 data B ranges to the stock
 * allocator and changes the allocation for the module audio buffers
 * to request SRAM instead of SDRAM.
 */

#include "bfin.hh"
#include "fwlayout.h"
#include "zoia.h"
#include "zpackage.h"

ZOIB_QUALITY(Quality::Ugly);

/* Build-time enables: bit n installs range n; nonzero makes jack buffers fast. */
#ifndef SRAM_RANGES
#define SRAM_RANGES 3u
#endif
#ifndef SRAM_JACK_BUFFERS
#define SRAM_JACK_BUFFERS 1
#endif

#define APPLIED_RANGE(n) (1u << (n))
#define APPLIED_HOOK 0x40u
#define APPLIED_JACK 0x80u

static struct range {
    uint32_t base, end;
    int userid;
    int index; /* -1: not installed */
    uint32_t served;
} ranges[] = {
    { FW_L1_B_FREE, FW_L1_B_END, 6, -1, 0 },
    { FW_L1_B_TESTER, FW_L1_B_TESTER_END, 7, -1, 0 },
};
#define RANGES (sizeof ranges / sizeof ranges[0])

ZOIB_ASSERT(APPLIED_RANGE(RANGES - 1) < APPLIED_HOOK, sram_range_bits);

static uint32_t applied;
static volatile uint32_t spilled; /* kind 1 requests no added heap could serve */
ZMETRIC_VAR(applied, applied);
ZMETRIC_VAR(spilled, spilled);

extern "C" void *sram_handler(unsigned size, uint32_t ret);
extern char sram_entry[];

/* Entered by JUMP.L from fw_hook_heap_full with R0 = 0, P0 = return address,
 * R7:4 and P5:4 already restored and the heap_malloc frame still linked. */
__asm__(".text\n\t.align 2\n\t.global _sram_entry\n\t.type _sram_entry,STT_FUNC\n"
        "_sram_entry:\n"
        "\tUNLINK;\n"
        "\t[--SP] = P0;\n"
        "\tSP += -12;\n"
        "\tR0 = R7;\n"
        "\tR1 = P0;\n"
        "\tP1.L = _sram_handler;\n"
        "\tP1.H = _sram_handler;\n"
        "\tCALL (P1);\n"
        "\tSP += 12;\n"
        "\tP0 = [SP++];\n"
        "\tJUMP (P0);\n"
        "\t.size _sram_entry, .-_sram_entry\n");

/* Runs inside fw_alloc with interrupts off. R7 holds the size only at the
 * kind 1 return address; every other miss returns 0 unchanged. */
void *sram_handler(unsigned size, uint32_t ret)
{
    if (ret != (uint32_t)fw_alloc_heap1_return) {
        return 0;
    }
    for (struct range *r = ranges; r < ranges + RANGES; ++r) {
        if (r->index < 0) {
            continue;
        }
        void *p = fw_heap_malloc(r->index, size);
        if (p) {
            ++r->served;
            return p;
        }
    }
    spilled = spilled + 1;
    return 0;
}

struct heap_use {
    uint32_t usable, live, largest;
};

/* Header: start, usable, userid, break, next, rover, free list. A free
 * block is {size, heap id, next}; the space above the break is free too. */
static struct heap_use heap_use(int index)
{
    struct heap_use u = { 0, 0, 0 };
    bfin::irq_guard lock;
    volatile uint32_t *h = fw_heap_list;
    for (int i = 0; h && i < index; ++i) {
        h = (volatile uint32_t *)h[4];
    }
    if (h) {
        uint32_t free = h[0] + h[1] - h[3];
        u.usable = h[1];
        u.largest = free;
        unsigned blocks = 0;
        for (volatile uint32_t *b = (volatile uint32_t *)h[6]; b && blocks < 4096;
             b = (volatile uint32_t *)b[2], ++blocks) {
            free += b[0];
            if (b[0] > u.largest) {
                u.largest = b[0];
            }
        }
        u.live = u.usable - free;
    }
    return u;
}

/* Uninstalled ranges report index ~0u and zero usage. */
static struct heap_use range_use(unsigned n)
{
    return ranges[n].index < 0 ? (struct heap_use){ 0, 0, 0 } : heap_use(ranges[n].index);
}

#define RANGE_METRICS(n) \
    static uint32_t index##n(void) { return (uint32_t)ranges[n].index; } \
    static uint32_t usable##n(void) { return range_use(n).usable; } \
    static uint32_t live##n(void) { return range_use(n).live; } \
    static uint32_t largest##n(void) { return range_use(n).largest; } \
    ZMETRIC_FN(index##n, index##n); \
    ZMETRIC_FN(usable##n, usable##n); \
    ZMETRIC_FN(live##n, live##n); \
    ZMETRIC_FN(largest##n, largest##n); \
    ZMETRIC_VAR(served##n, ranges[n].served)

RANGE_METRICS(0);
RANGE_METRICS(1);
ZOIB_ASSERT(RANGES == 2, sram_range_metrics);

/* Locked commit: heap_install leaves the list unchanged on refusal.
 * Only install the failure jump when at least one heap was accepted. */
static bool install_heaps() noexcept
{
    uint32_t done = 0;
    for (unsigned i = 0; i < RANGES; ++i) {
        struct range *r = &ranges[i];
        if (!(SRAM_RANGES & APPLIED_RANGE(i))) {
            continue;
        }
        int next = (int)fw_heap_count;
        if (fw_heap_install((void *)r->base, r->end - r->base, r->userid) == next) {
            r->index = next;
            done |= APPLIED_RANGE(i);
        }
    }
    if (done) applied |= done | APPLIED_HOOK;
    return done != 0;
}

ZHOOK_JUMP_IF(fw_hook_heap_full, sram_entry, install_heaps);
#if SRAM_JACK_BUFFERS
ZHOOK_TRY16(fw_hook_jack_buffer_kind, FW_JACK_KIND_STOCK, FW_JACK_KIND_FAST);
#endif

zoib_result zoib_init(const void *previous)
{
    if (previous) return ZOIB_ENOTSUP;
    if (fw_heap_count != FW_STOCK_HEAPS) return ZOIB_EGUARD;
    // Only the foreground installer changes firmware code or registers heaps.
    if (SRAM_JACK_BUFFERS && *fw_hook_jack_buffer_kind == FW_JACK_KIND_STOCK)
        applied = APPLIED_JACK;
    return ZOIB_OK;
}
