/* Only MIDI clock consumers pull this member from libzgraph. */
#include "zmod_api.h"
#include "zpackage.h"

const struct zoib_ZCLOCK_v2 *import_clock ZOIB_IMPORTS;

zoib_result zmod_clock_read(struct zclock_sample *sample)
{
    return import_clock->read(sample);
}

zoib_result zmod_clock_master(unsigned id, uint32_t owner)
{
    return import_clock->master(id, owner);
}
