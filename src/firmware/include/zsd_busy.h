#ifndef ZOIB_SD_BUSY_H
#define ZOIB_SD_BUSY_H
#include "zoia.h"

static inline int zsd_busy(void)
{
    const volatile unsigned *q = fw_sd_queue;
    /* Stock leaves DMAEN latched after a completed single-sector read. */
    const unsigned dma4_run = 8u;
    return fw_fs_busy || fw_sd_request || fw_sd_watchdog || (fw_dma4_irq_status & dma4_run) ||
           (q && (q[0] || q[1] || q[2]));
}
#endif
