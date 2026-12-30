#include "usage.h"
#include "result.h"

static int run(const struct invocation *cmd)
{
    if (!check_commands()) {
        diagnose(cmd->path.command->name, ZOIB_EINVAL);
        return 1;
    }
    printf("## SYNOPSIS\n\n    %s\n    %s\n", root_usage, help_usage);
    option_help(stdout, { nullptr, &cmd_help }, Layout::Markdown);
    section(global_title);
    option_help(stdout, { nullptr, &cmd_zoib }, Layout::Markdown);
    all_commands(Layout::Markdown);
    return 0;
}

extern const struct command cmd_manual = {
    .name = "manual", .audience = Audience::Hidden, .run = run,
};
