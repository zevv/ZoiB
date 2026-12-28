/* Stock SD busy state that zsd_busy() reads: fw_fs_busy 0x01002ef0,
 * fw_fs_dirty 0x01002ef4, fw_sd_request 0x01030e74, fw_sd_watchdog
 * 0x01030e6c, fw_dma4_irq_status 0xffc00d28 and the words at fw_sd_queue
 * 0x01002ea8. Include before the firmware source. */
#ifndef TEST_STOCK_SD_BUSY_H
#define TEST_STOCK_SD_BUSY_H

static unsigned fw_fs_busy, fw_fs_dirty, fw_sd_request, fw_sd_watchdog, fw_dma4_irq_status;
static unsigned stock_sd_queue[3];
static const unsigned *fw_sd_queue = stock_sd_queue;

/* Idle controller, clean FS. */
static inline void stock_sd_busy_reset(void)
{
    fw_fs_busy = fw_fs_dirty = fw_sd_request = fw_sd_watchdog = fw_dma4_irq_status = 0;
    for (unsigned i = 0; i < 3; ++i) stock_sd_queue[i] = 0;
}

#endif
