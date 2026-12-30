#include "usage.h"
#include <string.h>

const char help_usage[] = "zoib help [options] [<command> [<subcommand>]]";
static const struct option options[] = {
    { .name = "--all", .arg = nullptr, .summary = "show complete help for all commands",
      .alias = "-a", .help = HelpMode::HelpAll },
    {0}
};

/* Help modifies the target path instead of consuming it as operands. */
HelpMode help_token(const struct invocation *cmd, const char *word)
{
    if (!cmd->argc && !has_help(cmd->help, HelpMode::Help) && !strcmp(word, cmd_help.name)) return HelpMode::Help;
    if (cmd->path.command == &cmd_zoib && !strcmp(word, "--help-all")) return HelpMode::HelpAll;
    return HelpMode::Execute;
}

static void children(FILE *f, const struct command *parent)
{
    const struct command *c;
    for (size_t i = 0; (c = child_at(parent, i)); ++i) {
        if (c->audience != Audience::Regular) continue;
        const char *text = c->brief ? c->brief : c->summary;
        if (text) fprintf(f, "  %-10s: %s\n", c->name, text);
        else fprintf(f, "  %s\n", c->name);
    }
}

static void globals(FILE *f)
{
    option_help(f, { nullptr, &cmd_zoib }, Layout::Terminal);
}

void describe(FILE *f, const struct path *path)
{
    const struct command *c = path->command;
    if (c == &cmd_zoib) {
        fprintf(f, "usage: %s\n   or: %s\n\nAvailable subcommands:\n\n", root_usage, help_usage);
        children(f, c);
        option_help(f, { nullptr, &cmd_help }, Layout::Terminal);
        globals(f);
        return;
    }
    usage(f, *path, Layout::Terminal);
    if (c->summary) fprintf(f, "\n%s%s\n", c->summary, executable(c) ? "" : ":");
    if (c->children) {
        fputc('\n', f);
        children(f, c);
    }
    option_help(f, *path, Layout::Terminal);
    globals(f);
    if (c->notes) fprintf(f, "\n%s\n", c->notes);
    if (c->detail) fprintf(f, "\n%s\n", c->detail);
}

static int run(const struct invocation *cmd)
{
    if (has_help(cmd->help, HelpMode::HelpAll)) {
        all_commands(Layout::Terminal);
        option_help(stdout, { nullptr, &cmd_help }, Layout::Terminal);
        globals(stdout);
    } else describe(stdout, &cmd->path);
    return 0;
}

extern const struct command cmd_help = {
    .name = "help",
    .audience = Audience::Hidden,
    .options = options,
    .run = run,
};
