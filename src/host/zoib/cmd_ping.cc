#include "device.h"

static zoib_result ping(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    zoib_result rc = zoib_ping(d->session);
    if (rc == ZOIB_OK && puts("ok") < 0) rc = ZOIB_EIO;
    return rc;
}

extern const struct command cmd_ping = {
    .name = "ping",
    .summary = "monitor request and reply",
    .brief = "monitor connectivity",
    .connected = ping,
};
