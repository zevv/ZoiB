#ifndef ZOIB_INSTALL_H
#define ZOIB_INSTALL_H
#include "interfaces.h"
#include "zinstall.h"
#include "zsched.h"
#include "zfs.h"

struct zoib_runtime_exports {
    struct zoib_INSTALL_v5 install;
    struct zoib_SCHED_v1 sched;
    struct zoib_SDFS_v2 fs;
    struct zoib_COMMIT_v1 commit;
};
zoib_result zoib_defer(zoib_registration *);
extern struct zoib_runtime_exports zoib_exports;
extern const uint8_t zoib_load_base[];
void zoib_install_start(void);

/* For an exact SD reread after checked discovery. Cancel any pending runtime
 * write and borrow provisional space below the exclusive high bound without
 * advancing the cursor. Write file only on success. */
zoib_result zoib_install_target(const uint8_t header[ZPK_HEADER], uint8_t **file, uint32_t high);

/* Open a complete file at its exact provisional target before install.
 * Write pkg only on success. Keep its bytes stable until relocated in place. */
struct zoib_package {
    const void *bytes;
    struct zpk_metadata meta;
};
zoib_result zoib_package_open(struct zoib_package *pkg, const void *bytes, unsigned size);

/* Use the same exclusive high bound as provisional placement. The CRC
 * check is optional. Both outputs are required: write destination only on
 * success, and failure_stage only on an installation error. Missing required
 * arguments leave both outputs untouched. */
zoib_result zoib_install(const struct zoib_package *pkg, const uint32_t *expected_crc,
                         uint32_t high, uint32_t *destination, enum zoib_stage1_error_stage *failure_stage);
#endif
