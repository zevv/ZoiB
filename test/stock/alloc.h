/* Stock heap: fw_alloc 0xffa031f4, SDRAM only here, and fw_free
 * 0xffa032bc, both counted. fail_alloc makes fw_alloc return 0. */
#ifndef TEST_STOCK_ALLOC_H
#define TEST_STOCK_ALLOC_H
#include <assert.h>
#include <stdlib.h>
#include "ztypes.h"

static int allocs, frees, fail_alloc;

void *fw_alloc(int kind, unsigned n)
{
    assert(kind == ZALLOC_SDRAM);
    if (fail_alloc) return 0;
    ++allocs;
    return calloc(1, n);
}

void fw_free(void *p)
{
    ++frees;
    free(p);
}

/* Nothing allocated or freed, every allocation succeeds. */
static void stock_alloc_reset(void) { allocs = frees = fail_alloc = 0; }

#endif
