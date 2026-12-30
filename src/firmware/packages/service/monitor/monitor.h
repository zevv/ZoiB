/* Private glue between the MIDI router and the MONITOR service. */
#ifndef ZMON_BOX_MONITOR_H
#define ZMON_BOX_MONITOR_H

#include "zmon.h"
#include "zinstall.h"
#include "zsched.h"
#include "wire/monitor.h"

struct zmon_imports {
    const struct zoib_INSTALL_v5 *install;
    const struct zoib_SCHED_v1 *sched;
};
extern struct zmon_imports zmon;

struct zmon_counts {
    uint32_t frames; /* Valid requests, including retries and one-way requests. */
    uint32_t errors; /* Complete malformed frames. */
    uint32_t drops;  /* Replies that did not fit in the transmit ring. */
};

extern struct zmon_counts zmon_counts;
int zmon_reset_pending(void);

extern "C" zoib_result zmon_command(uint8_t *payload, unsigned length,
                         unsigned *reply_length);
zoib_result zmet_command(uint8_t *payload, unsigned length, unsigned *reply_length);

#endif
