/* cc -std=c11 -Isrc/shared -Isrc/host/libzoib \
 *    -Isrc/host/libzoib/include -Isrc/host/libzoib/patch test/graph.c \
 *    src/host/libzoib/patch/graph.c -o /tmp/graph-test && /tmp/graph-test
 */
#include <assert.h>
#include "snapshot.h"

/* A saved audio cable survives when a missing custom module is replaced
 * by the proxy. The saved instance name need not match the jack name. */
static struct {
    uint8_t revision[4], source[ZPM_NODE_SIZE], source_name[3], output[5];
    uint8_t target[ZPM_NODE_SIZE], target_name[6], input[4], label[11], wire[9];
} graph = {
    {1}, {ZPM_NODE, 1, 0, 0, 0, 1}, "in", {ZPM_JACK, 0, 0, 1},
    {ZPM_NODE, 2, 0, 0, 0, 14, 1, 0, 16, [17] = 14}, "model",
    {ZPM_JACK, 0, 1, 0}, "unknown fn", {ZPM_WIRE, 0, 0, 0, 0, 16, 0, 0x10, 0x27}
};

zoib_result patch_snapshot(zoib_patch *patch, enum op op, struct reply *r)
{
    (void)patch;
    assert(op == GRAPH);
    *r = (struct reply){(const uint8_t *)&graph, sizeof graph};
    return ZOIB_OK;
}

zoib_result patch_type_page(zoib_patch *patch, uint32_t previous, struct reply *page, uint32_t *next)
{
    (void)patch; (void)previous; (void)page; (void)next;
    return ZOIB_ENOTSUP;
}

static zoib_result visit(void *ctx, const struct zoib_graph *g)
{
    ++*(unsigned *)ctx;
    assert(g->wire_count == 1 && g->wires[0].strength == 10000);
    assert(g->jack_count == 2 && g->jacks[0].audio && !g->jacks[1].audio);
    return ZOIB_OK;
}

int main(void)
{
    unsigned visits = 0;
    zoib_patch *patch = (void *)&graph;
    assert(zoib_patch_graph(patch, visit, &visits) == ZOIB_OK);
    graph.target[6] = 0; /* Stock module with the same jack label. */
    assert(zoib_patch_graph(patch, visit, &visits) == ZOIB_EBADMSG);
    graph.target[6] = 1;
    graph.label[0] = 'x'; /* Ordinary custom CV input. */
    assert(zoib_patch_graph(patch, visit, &visits) == ZOIB_EBADMSG);
    graph.label[0] = 'u';
    graph.input[2] = 0; /* Not an input. */
    assert(zoib_patch_graph(patch, visit, &visits) == ZOIB_EBADMSG);
    assert(visits == 1);
    return 0;
}
