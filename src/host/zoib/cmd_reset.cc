#include "device.h"

static zoib_result reset(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    d->where = "reset";
    return zoib_reset(d->session);
}

extern const struct command cmd_reset = {
    .name = "reset",
    .todo = "TODO: reset effects and risks",
    .connected = reset,
};
