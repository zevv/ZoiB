#ifndef ZASSET_H
#define ZASSET_H
#include "ztypes.h"
#include "zoib_result.h"

/* Linked privately into each SD-backed effect. Exactly one live owner per
 * package. begin/step run in foreground while muted, release also runs on
 * failure or cancellation. step returns an error or sets done (0 to yield,
 * 1 to publish). The file is borrowed until release or asset_drop_file. */
enum { READING, PREPARING, READY };
struct asset_format {
    int (*browsing)(void);
    int (*filename)(const uint8_t *key, char *out);
    int (*accept)(unsigned bytes);
    void (*reset)(zinst_t *inst);
    zoib_result (*begin)(zinst_t *inst, const void *file, unsigned bytes);
    zoib_result (*step)(zinst_t *inst, int *done);
    void (*release)(void);
};
extern const struct asset_format asset_format;
extern const struct zoib_SCHED_v1 *asset_sched;
extern const struct zoib_SDFS_v1 *asset_fs;
zoib_result asset_attach(zinst_t *inst, volatile int *status);
void asset_detach(zinst_t *inst);
/* Optional during step, after copying the last byte needed from the file. */
void asset_drop_file(void);
int asset_can_pick(void);
void asset_selected(void);
#endif
