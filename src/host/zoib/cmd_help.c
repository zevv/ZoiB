#include "usage.h"
#include <string.h>

const char help_usage[] = "zoib help [--all | <command> [<subcommand>]]";

/* Help modifies the target path instead of consuming it as operands. */
enum help_mode help_token(const struct invocation *cmd, const char *word)
{
    static const struct {
        const char *word;
        enum help_mode mode;
        int after_help;
    } aliases[] = {
        { "-h", HELP, 0 }, { "--help", HELP, 0 }, { "--help-all", HELP_ALL, 0 },
        { "-a", HELP_ALL, 1 }, { "--all", HELP_ALL, 1 }, {0}
    };
    if (!cmd->argc && !(cmd->help & HELP) && !strcmp(word, cmd_help.name)) return HELP;
    for (size_t i = 0; aliases[i].word; ++i) {
        if (aliases[i].mode == HELP_ALL && cmd->path.command != &cmd_zoib) continue;
        if (aliases[i].after_help && !(cmd->help & HELP)) continue;
        if (!strcmp(word, aliases[i].word)) return aliases[i].mode;
    }
    return EXECUTE;
}

static void children(FILE *f, const struct command *parent)
{
    const struct command *c;
    for (size_t i = 0; (c = child_at(parent, i)); ++i) {
        if (c->audience != REGULAR) continue;
        const char *text = c->brief ? c->brief : c->summary;
        if (text) fprintf(f, "   %-*s %s", parent == &cmd_zoib ? 10 : 12, c->name, text);
        else {
            fprintf(f, "   %-*s", parent == &cmd_zoib ? 0 : 12, c->name);
            synopsis(f, c);
        }
        fputc('\n', f);
    }
}

void describe(FILE *f, const struct path *path)
{
    const struct command *c = path->command;
    if (c == &cmd_zoib) {
        fprintf(f, "usage: %s\n   or: %s\n\n", root_usage, help_usage);
        children(f, c);
        fprintf(f, "\n%s", global_title);
        option_help(f, c, TERMINAL);
        return;
    }
    usage(f, path, TERMINAL);
    if (c->summary) fprintf(f, "\n%s%s\n", c->summary, executable(c) ? "" : ":");
    if (c->children) {
        fputc('\n', f);
        children(f, c);
    }
    option_help(f, c, TERMINAL);
    if (c->notes) fprintf(f, "\n%s\n", c->notes);
    if (c->detail) fprintf(f, "\n%s\n", c->detail);
}

static int run(const struct invocation *cmd)
{
    if (cmd->help & HELP_ALL) all_commands(TERMINAL);
    else describe(stdout, &cmd->path);
    return 0;
}

const struct command cmd_help = {
    .name = "help", .audience = HIDDEN, .run = run,
};
