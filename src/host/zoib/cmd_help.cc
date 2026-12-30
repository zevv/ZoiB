#include "usage.h"
#include <string.h>

const char help_usage[] = "zoib help [options] [<command> [<subcommand>]]";
static const struct option options[] = {
    { .name = "--all", .arg = nullptr, .summary = "show complete help for all commands",
      .alias = "-a", .help = HELP_ALL },
    {0}
};

/* Help modifies the target path instead of consuming it as operands. */
enum help_mode help_token(const struct invocation *cmd, const char *word)
{
    if (!cmd->argc && !(cmd->help & HELP) && !strcmp(word, cmd_help.name)) return HELP;
    if (cmd->path.command == &cmd_zoib && !strcmp(word, "--help-all")) return HELP_ALL;
    return EXECUTE;
}

static void children(FILE *f, const struct command *parent)
{
    const struct command *c;
    for (size_t i = 0; (c = child_at(parent, i)); ++i) {
        if (c->audience != REGULAR) continue;
        const char *text = c->brief ? c->brief : c->summary;
        if (text) fprintf(f, "  %-10s: %s\n", c->name, text);
        else fprintf(f, "  %s\n", c->name);
    }
}

static void globals(FILE *f)
{
    option_help(f, { nullptr, &cmd_zoib }, TERMINAL);
}

void describe(FILE *f, const struct path *path)
{
    const struct command *c = path->command;
    if (c == &cmd_zoib) {
        fprintf(f, "usage: %s\n   or: %s\n\nAvailable subcommands:\n\n", root_usage, help_usage);
        children(f, c);
        option_help(f, { nullptr, &cmd_help }, TERMINAL);
        globals(f);
        return;
    }
    usage(f, *path, TERMINAL);
    if (c->summary) fprintf(f, "\n%s%s\n", c->summary, executable(c) ? "" : ":");
    if (c->children) {
        fputc('\n', f);
        children(f, c);
    }
    option_help(f, *path, TERMINAL);
    globals(f);
    if (c->notes) fprintf(f, "\n%s\n", c->notes);
    if (c->detail) fprintf(f, "\n%s\n", c->detail);
}

static int run(const struct invocation *cmd)
{
    if (cmd->help & HELP_ALL) {
        all_commands(TERMINAL);
        option_help(stdout, { nullptr, &cmd_help }, TERMINAL);
        globals(stdout);
    } else describe(stdout, &cmd->path);
    return 0;
}

extern const struct command cmd_help = {
    .name = "help",
    .audience = HIDDEN,
    .options = options,
    .run = run,
};
