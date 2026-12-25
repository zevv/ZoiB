#include "usage.h"
#include "result.h"

static int run(const struct invocation *cmd)
{
    if (!check_commands()) {
        diagnose(cmd->path.command->name, ZOIB_EINVAL);
        return 1;
    }
    printf("## SYNOPSIS\n\n    %s\n    %s\n", root_usage, help_usage);
    section(global_title);
    option_help(stdout, &cmd_zoib, MARKDOWN);
    all_commands(MARKDOWN);
    return 0;
}

const struct command cmd_manual = {
    .name = "manual", .audience = HIDDEN, .run = run,
};
