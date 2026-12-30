#ifndef ZOIB_INTERFACES_H
#define ZOIB_INTERFACES_H

#include "stage1.h"
#include "zgraph.h"
#include "zpackage.h"

struct zoib_provider {
    struct zpk_interface id;
    const void *table;
};
struct zoib_publication;

/* Find an exact built-in name, even before installer start. ENOENT leaves out untouched. */
zoib_result zoib_find_builtin(const struct zpk_name *name, struct zoib_provider *out);
/* Find an exact active provider name; ENOENT leaves out untouched. */
zoib_result zoib_find_provider(const struct zpk_name *name, struct zoib_provider *out);
/* Commit prepared runtime bookkeeping; infallible and calls no package code. */
void zoib_publish(const struct zoib_publication *publication);

/* Resolve one validated prefix against every validated prefix. Record unique
 * provider indices in the node's reserved edge slots. The caller sets the
 * graph result from the returned status. */
zoib_result zoib_resolve(struct zgraph_node *nodes, unsigned count, unsigned index);

/* The caller supplies a prepared publication, validated contract and writable
 * import fields (one native pointer per requirement), with no overlap with
 * published storage. The borrowed declarations and validated hook records
 * must remain unchanged through return; nullptr or a zero count denotes no
 * hooks. Preserve defined initializer results; map invalid ones to EINVAL. */
zoib_result zoib_bind(const struct zoib_publication *publication, const struct zpk_contract *pkg,
                      void *imports, zoib_initializer *init, const struct zoib_hooks *hooks,
                      const void *previous);

/* Dispatch a validated, nonnull retirement entry after replacement. */
void zoib_package_retire(zoib_retirement *retire);

#endif
