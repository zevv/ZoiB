#ifndef ZOIB_CLI_DEVICE_H
#define ZOIB_CLI_DEVICE_H
#include "commands.h"
#include "zoib.h"

/* Borrowed for one validated operation; the dispatcher owns all handles. */
struct device {
    zoib_session *session;
    zoib_sd *sd;
    zoib_patch *patch;
    const char *where; /* NULL if the failure has already been reported. */
};

int device_run(const struct invocation *);
#endif
