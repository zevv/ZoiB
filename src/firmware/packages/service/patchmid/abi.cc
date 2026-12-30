#include "live.h"
#include "abi.h"

ZOIB_QUALITY(Quality::Bad);
const struct zoib_ZLOOKUP_v3 *patch_zlookup ZOIB_IMPORTS;
const struct zoib_MIDI_v2 *patch_midi ZOIB_IMPORTS;
const struct zoib_COMMIT_v1 *patch_commit ZOIB_IMPORTS;

ZHOOK_ENTRY(fw_graph_tick, patch_tick);
ZHOOK_ENTRY(fw_inst_free, patch_free);

static zoib_result subscribe()
{
    return patch_midi->subscribe(ZPM_SERVICE, patchmid_command);
}

zoib_result zoib_init(const void *previous)
{
    if (previous) return ZOIB_ENOTSUP;
    return patch_commit->defer(subscribe);
}
