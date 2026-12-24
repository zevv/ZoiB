#ifndef ZGRAPH_H
#define ZGRAPH_H

#include "zoib_sd.h"

#define ZGRAPH_NODE_BYTES 56

/* Boot dependency ordering only; no SD I/O, package parsing or allocation. */
enum zgraph_result {
    ZGRAPH_UNRESOLVED = 0,
    ZGRAPH_PENDING = 1,
    ZGRAPH_LOADED = 2,
    ZGRAPH_MALFORMED = 3,
    ZGRAPH_DUPLICATE_NAME = 4,
    ZGRAPH_CYCLE = 8,
    ZGRAPH_BLOCKED = 9,
    ZGRAPH_LOAD_FAILED = 10,
    ZGRAPH_INTERFACE_ERROR = 11,
};

/* The validated prefix is back bytes below the node (zero means absent).
 * It occupies span bytes, immediately followed by the reserved edge slots. */
struct zgraph_node {
    struct zoib_sd_file file;
    unsigned back, span, ndeps, result, mark, next, attempt, destination, error_stage;
    zoib_result detail;
};

typedef char zgraph_node_size[sizeof(struct zgraph_node) == ZGRAPH_NODE_BYTES ? 1 : -1];

/* Requires a validated prefix. Use addresses because it is outside the node array. */
static inline const unsigned char *zgraph_prefix(const struct zgraph_node *node)
{
    return (const unsigned char *)((__UINTPTR_TYPE__)node - node->back);
}

/* Requires a validated prefix with at least one reserved edge slot. */
static inline unsigned *zgraph_edges(struct zgraph_node *node)
{
    return (unsigned *)((__UINTPTR_TYPE__)zgraph_prefix(node) + node->span);
}

/* Mark every copy of each duplicate canonical name in the fresh nodes. */
void zgraph_index(struct zgraph_node *nodes, unsigned count);

typedef zoib_result (*zgraph_load_fn)(void *context, struct zgraph_node *node);
/* Input results are pending, malformed, duplicate or interface error.
 * Pending edges are direct array indices. Load the smallest ready name;
 * only a callback returning ZOIB_OK satisfies other nodes. The callback may
 * update attempt, destination and error_stage. For a refused load, the
 * graph sets ZGRAPH_LOAD_FAILED and records the callback's result as detail.
 * Load and out are required; nodes may be null only when count is zero.
 * On ZOIB_OK, *out receives the number loaded (possibly zero). Invalid
 * arguments (ZOIB_EINVAL) or graph data (ZOIB_EBADMSG) leave *out untouched
 * and invoke no callbacks. */
zoib_result zgraph_run(struct zgraph_node *nodes, unsigned count, zgraph_load_fn load,
                       void *context, unsigned *out);

#endif
