#ifndef ZOIB_CLI_DEVICE_H
#define ZOIB_CLI_DEVICE_H
#include "commands.h"
#include "zoib.h"

/* The command borrows this owner. Destroy all handles before closing MIDI. */
struct device {
    zoib_session *session = nullptr;
    zoib_sd *sd = nullptr;
    zoib_patch *patch = nullptr;
    const char *where = "error"; /* nullptr if the failure has already been reported. */

    device() = default;
    device(const device &) = delete;
    device &operator=(const device &) = delete;
    ~device();
};

int device_run(const struct invocation *);
#endif
