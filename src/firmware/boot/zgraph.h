#ifndef ZGRAPH_H
#define ZGRAPH_H

#include "zoib_sd.h"

#define ZGRAPH_NODE_BYTES 56

/* Boot dependency ordering only; no SD I/O, package parsing or allocation. */
enum class GraphResult : unsigned {
    Unresolved = 0,
    Pending = 1,
    Loaded = 2,
    Malformed = 3,
    DuplicateName = 4,
    Cycle = 8,
    Blocked = 9,
    LoadFailed = 10,
    InterfaceError = 11,
};

enum class ErrorStage : unsigned;

/* The validated prefix is back bytes below the node (zero means absent).
 * It occupies span bytes, immediately followed by the reserved edge slots. */
struct zgraph_node {
    struct zoib_sd_file file;
    unsigned back, span, ndeps;
    GraphResult result;
    unsigned mark, next, attempt, destination;
    ErrorStage error_stage;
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
 * graph sets GraphResult::LoadFailed and records the callback's result as detail.
 * Load and out are required; nodes may be null only when count is zero.
 * On ZOIB_OK, *out receives the number loaded (possibly zero). Invalid
 * arguments (ZOIB_EINVAL) or graph data (ZOIB_EBADMSG) leave *out untouched
 * and invoke no callbacks. */
zoib_result zgraph_run(struct zgraph_node *nodes, unsigned count, zgraph_load_fn load,
                       void *context, unsigned *out);

#endif
