#ifndef ZASSET_H
#define ZASSET_H
#include "ztypes.h"
#include "zoib_result.h"
#include "zasset_api.h"
#include "zmod.h"

/* Linked privately into each SD-backed effect. Exactly one live owner per
 * package. begin/step run in foreground while muted, release also runs on
 * failure or cancellation. step returns an error or sets done (0 to yield,
 * 1 to publish). The file is borrowed until release or asset_drop_file.
 * ZBASE owns the file option (zasset_api.h); type.busy is asset_busy. */
enum class AssetStatus { Reading, Preparing, Ready };
struct asset_format {
    struct zasset_type type;
    int (*accept)(unsigned bytes);
    void (*reset)(zinst_t *inst);
    zoib_result (*begin)(zinst_t *inst, const void *file, unsigned bytes);
    zoib_result (*step)(zinst_t *inst, int *done);
    void (*release)(void);
};
extern const struct asset_format asset_format;
extern const struct zoib_SCHED_v1 *asset_sched;
extern const struct zoib_SDFS_v2 *asset_fs;
/* Binds inst to asset_format.type, also when the reader refuses it. */
zoib_result asset_attach(zinst_t *inst, volatile int *status);
void asset_detach(zinst_t *inst);
/* Optional during step, after copying the last byte needed from the file. */
void asset_drop_file(void);
int asset_busy(void);

/* Forwarders to ASSET for the descriptor. */
int asset_special(zinst_t *inst, int index);
void asset_pick(zinst_t *inst, int index, zasset_done done);
const char *asset_label(int instance, int index, int value);
extern "C" void asset_codec(zinst_t *inst, void **buf, unsigned *size, int save);
#define ZASSET_REGISTER(c) \
    ZMOD_REGISTER_EDITOR(c, asset_label, asset_special, asset_pick, asset_codec, ZASSET_RECORD_SIZE)
#endif
