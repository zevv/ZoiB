#ifndef ZOIB_CLI_METER_H
#define ZOIB_CLI_METER_H
#include "zoib.h"

/* Tenths of a percent. Keep a representative reading and the worst observed
 * block in each time slice. Frequent command syncs must not bias the median. */
struct dsp_reading {
    uint16_t tenths, peak;
    uint8_t source;
};

struct dsp_meter {
    struct {
        int64_t time;
        struct dsp_reading sample;
    } slots[11]; /* a trailing second can straddle eleven 100 ms slices */
    struct dsp_reading reported;
    int64_t sent;
};

/* Return nonzero when reported should be published. now is monotonic ms. */
int dsp_update(struct dsp_meter *, const struct zoib_observation *, int64_t now, int force);
#endif
