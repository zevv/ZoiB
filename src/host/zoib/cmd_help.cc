#include "usage.h"

static const struct option options[] = {
    { .name = "--all", .summary = "List all commands", .alias = "-a", .help = HelpMode::HelpAll },
    {0}
};

static int run(const struct invocation *cmd)
{
    if (has_help(cmd->help, HelpMode::HelpAll)) command_index(stdout);
    else describe(stdout, cmd->path);
    return 0;
}

extern const struct command cmd_help = {
    .name = "help",
    .audience = Audience::Hidden,
    .options = options,
    .run = run,
};
