#include "device.h"

static zoib_result reset(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    d->where = "reset";
    return zoib_reset(d->session);
}

const struct command cmd_reset = {
    .name = "reset", .connected = reset,
    .todo = "TODO: reset effects and risks",
};
