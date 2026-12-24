#ifndef ZOIB_NAM_H
#define ZOIB_NAM_H
#include "zoia.h"
#include "fwlayout.h"
#include "znam_model.h"
#include "zasset.h"

struct nam_state {
    volatile int status;
    struct work *fast;
    struct model model;
    struct history history;
};

/* One instance claims the firmware's unused L1 bank for histories.
 * L1 keeps no state across a reboot: a stale claim needs the magic by chance. */
enum { NAM_MAGIC = 0x4b4e425a };
struct nam_bank {
    uint32_t magic;
    void *owner;
    struct bank bank;
};
ZOIB_ASSERT(FW_L1_B_FREE < FW_L1_B_END &&
            sizeof(struct nam_bank) <= FW_L1_B_END - FW_L1_B_FREE, nam_bank_fits);

/* L1 data A below the cache half, or the scratchpad. */
static inline int nam_l1(const void *p, unsigned bytes)
{
    uintptr_t at = (uintptr_t)p;
    return (at >= 0xff800000u && at <= 0xff804000u-bytes) ||
           (at >= 0xffb00000u && at <= 0xffb01000u-bytes);
}

/* Zero the L1 state. SDRAM history is the caller's. */
static inline void nam_l1_clear(struct work *w)
{
    memset(w->pool[AUX], 0, sizeof(struct aux));
    memset(w->pool[BANK], 0, sizeof(struct bank));
    memset(w->rings, 0, sizeof w->rings);
}

/* Return 0 if L1 is short or another instance holds the bank. */
static inline struct work *nam_l1_alloc(void *owner, struct history *history)
{
    /* Take the small block first: the scratchpad heap precedes data A.
     * Reject the allocator's SDRAM fallback: the kernels need real L1. */
    struct aux *aux = fw_alloc(ZALLOC_FAST, sizeof *aux);
    struct work *w = fw_alloc(ZALLOC_FAST, sizeof *w);
    struct nam_bank *bank = (struct nam_bank *)FW_L1_B_FREE;
    int held = bank->magic == NAM_MAGIC && bank->owner;
    if (!nam_l1(aux, sizeof *aux) || !nam_l1(w, sizeof *w) || held) {
        if (w) fw_free(w);
        if (aux) fw_free(aux);
        return 0;
    }
    bank->magic = NAM_MAGIC;
    bank->owner = owner;
    nam_attach(w, aux, &bank->bank, history);
    nam_l1_clear(w);
    return w;
}

static inline void nam_l1_free(struct work *w)
{
    if (!w) return;
    ((struct nam_bank *)FW_L1_B_FREE)->owner = 0;
    fw_free(w->pool[AUX]);
    fw_free(w);
}

enum { NAM_STORAGE = sizeof(struct nam_state) + sizeof(struct nam_file) };
static inline struct nam_file *nam_storage(struct nam_state *s)
{
    return (struct nam_file *)(s+1);
}

typedef void (*nam_done)(const uint8_t *opts);
int nam_special(zinst_t *inst, int index);
void nam_pick(zinst_t *inst, int index, nam_done done);
const char *nam_label(int instance, int index, int value);
#endif
