#include "device.h"

static zoib_result reset(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    d->where = "reset";
    return zoib_reset(d->session);
}

extern const struct command cmd_reset = {
    .name = "reset",
    .summary = "reboot; unsaved edits and packages loaded into RAM are lost",
    .brief = "reboot; unsaved edits are lost",
    .todo = "TODO: reset effects and risks",
    .connected = reset,
};
