#ifndef ZOIB_NAM_H
#define ZOIB_NAM_H
#include "zoia.h"
#include "znam_model.h"
#include "zasset.h"

struct nam_state {
    volatile int status;
    struct work *fast;
    struct model model;
    struct history history;
};

/* Zero the fast state. SDRAM history is the caller's. */
static inline void nam_fast_clear(struct work *w)
{
    memset(w->pool[(int)Pool::Aux], 0, sizeof(struct aux));
    for (int k = 0; k < FAST_RINGS; ++k) memset(w->pool[(int)Pool::Fast + k], 0, nam_fast[k].bytes);
    memset(w->rings, 0, sizeof w->rings);
}

/* Free the blocks of w, then w. aux->rings is the start of aux. */
ZOIB_ASSERT(__builtin_offsetof(struct aux, rings) == 0, nam_aux_rings);
static inline void nam_fast_free(struct work *w)
{
    if (!w) return;
    for (int p = 0; p < POOLS; ++p)
        if (p != (int)Pool::Work && p != (int)Pool::Sdram && w->pool[p]) fw_free(w->pool[p]);
    fw_free(w);
}

/* Take fast memory, most critical first: work, aux, then the FAST rings in
 * rank order. The allocator gives SDRAM when fast memory is short; that is
 * slower but correct. Return 0 only if the allocator returns null. */
static inline struct work *nam_fast_alloc(struct history *history)
{
    struct work *w = (struct work *)fw_alloc(ZALLOC_FAST, sizeof *w + COPY_PAD);
    if (!w) return 0;
    /* fw_alloc zeroes the block: each pool pointer starts null. */
    w->pool[(int)Pool::Work] = w->rings;
    w->pool[(int)Pool::Sdram] = history->ring;
    struct aux *aux = (struct aux *)fw_alloc(ZALLOC_FAST, sizeof *aux);
    int ok = aux != 0;
    if (ok) w->pool[(int)Pool::Aux] = aux->rings;
    for (int k = 0; ok && k < FAST_RINGS; ++k)
        ok = (w->pool[(int)Pool::Fast + k] = (uint8_t *)fw_alloc(ZALLOC_FAST, nam_fast[k].bytes + COPY_PAD)) != 0;
    if (!ok) {
        nam_fast_free(w);
        return 0;
    }
    nam_fast_clear(w);
    return w;
}

constexpr int NAM_STORAGE = sizeof(struct nam_state) + sizeof(struct nam_file);
static inline struct nam_file *nam_storage(struct nam_state *s)
{
    return (struct nam_file *)(s+1);
}

#endif
