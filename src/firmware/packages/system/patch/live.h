/* Private to PATCH. Live references are main-loop borrows only. */
#ifndef ZPATCH_LIVE_H
#define ZPATCH_LIVE_H
#include "zmod_api.h"
#include "zpatch.h"

typedef unsigned word;
typedef struct {
    zjack_t *source, *target;
    word gain, current, ramp, strength; /* target gain +8, serialized centidB +0x14 */
} cable;

enum { PATCH_STOCK_COUNT = 110 };
ZOIB_ASSERT(ZMOD_MAX_FID + 1u == ZPATCH_CUSTOM, patch_fid_domain);

extern const struct zoib_ZLOOKUP_v3 *patch_zlookup;

static inline zoib_result patch_lookup(unsigned fid, const struct zmod **out)
{
    if (fid > ZMOD_MAX_FID || !out) {
        return ZOIB_EINVAL;
    }
    if (!patch_zlookup || !patch_zlookup->lookup) {
        return ZOIB_EIO;
    }

    const struct zmod *m = 0;
    zoib_result rv = patch_zlookup->lookup(fid, &m);
    if (rv != ZOIB_OK) {
        return rv;
    }
    if (!m || m->fid != fid) {
        return ZOIB_EBADMSG;
    }

    *out = m;
    return ZOIB_OK;
}

int patch_readable(void);
zoib_result patch_observe(struct zpatch_observation *);
word patch_module_words(const zinst_t *);
zjack_t *patch_resolve(struct zpatch_port);
int patch_port(zjack_t *, struct zpatch_port *);
zoib_result patch_types(zpatch_catalog, void *, uint32_t *generation);
zoib_result patch_graph(const struct zpatch_visitor *, void *, unsigned *);
zoib_result patch_mutate(const struct zpatch_edit *, int *pending);
zoib_result patch_drain(int *pending);
#endif
