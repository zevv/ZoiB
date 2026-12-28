/* Package dependencies — direct provider indices in the caller's boot plan. */

#include "zgraph.h"

static int cmp_name(const struct zgraph_node *a, const struct zgraph_node *b)
{
    const unsigned char *p = (const unsigned char *)a->file.name.text;
    const unsigned char *q = (const unsigned char *)b->file.name.text;

    for (unsigned i = 0; i < ZPK_NAME_SIZE; ++i) {
        if (p[i] != q[i]) {
            return (int)p[i] - (int)q[i];
        }
    }

    return 0;
}

void zgraph_index(struct zgraph_node *nodes, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        if (nodes[i].result == ZGRAPH_DUPLICATE_NAME) {
            continue;
        }
        for (unsigned j = i + 1; j < count; ++j) {
            if (zpk_same_name(&nodes[i].file.name, &nodes[j].file.name)) {
                nodes[i].result = nodes[j].result = ZGRAPH_DUPLICATE_NAME;
            }
        }
    }
}

/* Search the residual graph for a nonempty path back to source. The source
 * index plus one stamps each visited node; its next field links the worklist.
 * Each reached node is expanded at most once per search, with bounded stack. */
static int in_cycle(struct zgraph_node *nodes, unsigned count, unsigned source)
{
    unsigned todo = source;
    unsigned stamp = source + 1;
    nodes[source].next = count;

    while (todo != count) {
        struct zgraph_node *node = &nodes[todo];
        const unsigned *edges = node->ndeps ? zgraph_edges(node) : 0;
        todo = node->next;

        for (unsigned i = 0; i < node->ndeps; ++i) {
            unsigned dep = edges[i];
            if (dep == source) {
                return 1;
            }

            struct zgraph_node *target = &nodes[dep];
            if (target->mark != stamp &&
                (target->result == ZGRAPH_PENDING || target->result == ZGRAPH_CYCLE)) {
                target->mark = stamp;
                target->next = todo;
                todo = dep;
            }
        }
    }

    return 0;
}

zoib_result zgraph_run(struct zgraph_node *nodes, unsigned count, zgraph_load_fn load,
                       void *context, unsigned *out)
{
    if (!out || !load || (count && !nodes)) {
        return ZOIB_EINVAL;
    }

    /* Validate every active edge before calling load, so a bad index cannot
     * activate a prefix of the plan. Nonpending rows may have no metadata or
     * incomplete edges. */
    for (unsigned i = 0; i < count; ++i) {
        struct zgraph_node *node = &nodes[i];
        if (node->result == ZGRAPH_PENDING) {
            if (node->ndeps && !node->back) {
                return ZOIB_EBADMSG;
            }
            const unsigned *edges = node->ndeps ? zgraph_edges(node) : 0;
            for (unsigned j = 0; j < node->ndeps; ++j) {
                if (edges[j] >= count) {
                    return ZOIB_EBADMSG;
                }
            }
        } else if (node->result != ZGRAPH_MALFORMED && node->result != ZGRAPH_DUPLICATE_NAME &&
                   node->result != ZGRAPH_INTERFACE_ERROR) {
            return ZOIB_EBADMSG;
        }
    }

    unsigned loaded = 0;
    for (;;) {
        unsigned best = count;
        int changed = 0;

        for (unsigned i = 0; i < count; ++i) {
            struct zgraph_node *node = &nodes[i];
            if (node->result != ZGRAPH_PENDING) {
                continue;
            }

            int ready = 1;
            const unsigned *edges = node->ndeps ? zgraph_edges(node) : 0;
            for (unsigned j = 0; j < node->ndeps; ++j) {
                unsigned result = nodes[edges[j]].result;
                if (result == ZGRAPH_LOADED) {
                    continue;
                }
                ready = 0;
                if (result != ZGRAPH_PENDING) {
                    node->result = ZGRAPH_BLOCKED;
                    changed = 1;
                    break;
                }
            }

            if (ready && (best == count || cmp_name(node, &nodes[best]) < 0)) {
                best = i;
            }
        }

        if (best != count) {
            struct zgraph_node *node = &nodes[best];
            zoib_result result = load(context, node);

            if (result == ZOIB_OK) {
                node->result = ZGRAPH_LOADED;
                ++loaded;
            } else {
                node->result = ZGRAPH_LOAD_FAILED;
                node->detail = result;
            }
        } else if (!changed) {
            break;
        }
    }

    /* A path back to its source can only contain members of cycles. Keep
     * proven cycles in the search graph, but prune proven nonmembers. */
    for (unsigned i = 0; i < count; ++i) {
        nodes[i].mark = 0;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (nodes[i].result == ZGRAPH_PENDING) {
            nodes[i].result = in_cycle(nodes, count, i) ? ZGRAPH_CYCLE : ZGRAPH_BLOCKED;
        }
    }

    *out = loaded;
    return ZOIB_OK;
}
