/* Stage0: run one trusted fixed executable after stock 5.41 SD readiness. */

#include "zoib_validate.h"
#include "bfin.hh"
#include "zoib_sd.h"

extern const zinfo_t zoib_info;

enum zoib_stage0_state {
    ZOIB_STAGE0_WAITING = 0,
    ZOIB_STAGE0_READING = 1,
    ZOIB_STAGE0_DONE = 2,
};

/* Resident diagnostics: the result is valid only in DONE and describes
 * validation, never the stage1 or package outcome. */
volatile enum zoib_stage0_state zoib_stage0_state = ZOIB_STAGE0_WAITING;
volatile zoib_result zoib_stage0_result = ZOIB_OK;

extern "C" int zoib_sd_ready(void);

ZHOOK_CALL(fw_hook_sd_ready, fw_sd_ready, zoib_sd_ready);

int zoib_sd_ready(void)
{
    static_assert(ZOIB_OK == 0 && ZOIB_EINVAL == 1 && ZOIB_EIO == 3 && ZOIB_ENOENT == 6 &&
                  ZOIB_ENOTSUP == 7 && ZOIB_ESTALE == 8 && ZOIB_EBADMSG == 9);
    static constexpr char messages[][21] = {
        "ZoiB OK", "ZoiB bad header", "", "SD read error", "", "",
        "ZoiB not found", "ZoiB version err", "ZoiB FW mismatch", "ZoiB corrupt",
    };
    const struct zoib_header *h = (const struct zoib_header *)ZOIB_BASE;
    zoib_result rv = ZOIB_OK;
    int ready = fw_sd_ready();

    /* Always call the original, even if the vendor revisits this path.
     * Never reload an aperture that may already contain live code. */
    if (!ready || zoib_stage0_state != ZOIB_STAGE0_WAITING) {
        return ready;
    }
    zoib_stage0_state = ZOIB_STAGE0_READING;

    /* Keep the existing SD boundary: positive length, zero absent, negative error. */
    int n = zoib_sd_read((void *)ZOIB_BASE, ZOIB_CAPACITY);
    if (n < 0) {
        rv = ZOIB_EIO;
    } else if (n == 0) {
        rv = ZOIB_ENOENT;
    }
    if (rv == ZOIB_OK) {
        rv = zoib_validate(h, (unsigned)n, zoib_info.build_id, mz_adler32);
    }

    zoib_stage0_result = rv;
    zoib_stage0_state = ZOIB_STAGE0_DONE;
    fw_display_send(0x11, sizeof messages[0], messages[rv], 0);
    if (rv == ZOIB_OK) {
        bfin::sync_code(ZOIB_BASE, (unsigned)n);
        ((void (*)(void))(ZOIB_BASE + ZOIB_HEADER))();
    } else {
        fw_delay_seconds(1.0f);
    }
    return ready;
}
