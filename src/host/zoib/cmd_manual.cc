#include "usage.h"
#include "result.h"

static int run(const struct invocation *cmd)
{
    if (!check_commands()) {
        diagnose(cmd->path.command->name, ZOIB_EINVAL);
        return 1;
    }
    manual(stdout);
    return 0;
}

extern const struct command cmd_manual = {
    .name = "manual", .audience = Audience::Hidden, .run = run,
};
