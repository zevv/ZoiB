/* The package builder derives the wire ABI from these table declarations. */
#include "live.h"

ZOIB_QUALITY(ZOIB_BAD);
const struct zoib_ZLOOKUP_v3 *patch_zlookup ZOIB_IMPORTS;

ZHOOK_ENTRY(fw_graph_tick, patch_tick);
ZHOOK_ENTRY(fw_inst_free, patch_free);

struct zoib_PATCH_v9 zoib_exports ZOIB_EXPORTS = {
    .capture = patch_capture,
    .begin = patch_begin,
    .replace = patch_replace,
    .status = patch_status,
    .params = patch_params,
    .param = patch_param,
    .types = patch_types,
    .graph = patch_graph,
    .edit = patch_edit,
    .observe = patch_observe,
    .cv = patch_cv,
};

zoib_result zoib_init(const void *previous)
{
    return previous ? ZOIB_ENOTSUP : ZOIB_OK;
}
