/* Command-line syntax, conversion and dispatch. No transport during parsing. */
#include "commands.h"
#include "device.h"
#include "usage.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int number(const char *text, int lo, int hi, int *out)
{
    char *end;
    errno = 0;
    long n = strtol(text, &end, 10);
    if (errno || end == text || *end || n < lo || n > hi) return 0;
    *out = (int)n;
    return 1;
}

const struct command *child_at(const struct command *parent, size_t i)
{
    if (parent == &cmd_zoib) return commands[i];
    if (!parent->children || !parent->children[i].name) return nullptr;
    return &parent->children[i];
}

static const struct command *child(const struct command *parent, const char *name)
{
    const struct command *c;
    for (size_t i = 0; (c = child_at(parent, i)); ++i)
        if (c != &cmd_help && !strcmp(c->name, name)) return c;
    return nullptr;
}

static int option_word(const char *s)
{
    return s[0] == '-' && s[1] && !(s[1] >= '0' && s[1] <= '9');
}

static const struct option *lookup(const struct command *scope, const char *word)
{
    size_t len = strcspn(word, "=");
    for (const struct option *o = scope->options; o && o->name; ++o) {
        if (o->alias && !strcmp(o->alias, word)) return o;
        if (strlen(o->name) == len && !strncmp(word, o->name, len)) return o;
    }
    return nullptr;
}

/* Help modifies the target path instead of consuming it as operands. */
static HelpMode help_token(const struct invocation *cmd, const char *word)
{
    if (!cmd->argc && !has_help(cmd->help, HelpMode::Help) && !strcmp(word, cmd_help.name)) return HelpMode::Help;
    if (cmd->path.command == &cmd_zoib && !strcmp(word, "--help-all")) return HelpMode::HelpAll;
    return HelpMode::Execute;
}

static const struct option *find_option(const struct invocation *cmd, const char *word)
{
    const struct option *o = lookup(&cmd_zoib, word);
    if (o) return o;
    if (cmd->path.command != &cmd_zoib) return lookup(cmd->path.command, word);
    return has_help(cmd->help, HelpMode::Help) ? lookup(&cmd_help, word) : nullptr;
}

struct parser {
    struct invocation cmd;
    size_t count;
    zoib::storage<const struct option *> seen;
};

static int given(const struct parser *p, const struct option *o)
{
    for (size_t i = 0; i < p->count; ++i) if (p->seen[i] == o) return 1;
    return 0;
}

static const char *fallback(const struct option *o)
{
    return o->choice ? o->choice(0) : o->fallback;
}

static int defaults(struct parser *p, const struct command *c)
{
    for (const struct option *o = c->options; o && o->name; ++o) {
        if (given(p, o)) continue;
        const char *value = o->env ? getenv(o->env) : nullptr;
        if (!value) value = fallback(o);
        if (value && !o->parse(&p->cmd, o, value)) return 0;
    }
    return 1;
}

/* Return the number of tokens consumed, or zero for a usage error. */
static int option(struct parser *p, const struct option *o, int argc, char **argv)
{
    const char *word = argv[0];
    if (!o || o->help != HelpMode::Execute) {
        fprintf(stderr, "error: unknown or misplaced option: %s\n", word);
        return 0;
    }
    if (!o->repeat && given(p, o)) {
        fprintf(stderr, "error: duplicate option: %s\n", o->name);
        return 0;
    }
    const char *value = strchr(word, '=');
    int tokens = 1;
    if (value) ++value;
    else if (o->arg && argc > 1 && !option_word(argv[1])) {
        value = argv[1];
        tokens = 2;
    }
    if (o->arg && (!value || !*value)) {
        fprintf(stderr, "error: missing value for %s\n", o->name);
        return 0;
    }
    if ((!o->arg && value) || !o->parse(&p->cmd, o, value)) {
        fprintf(stderr, "error: invalid %s: %s\n", o->name, value ? value : "");
        return 0;
    }
    if (!o->repeat) p->seen[p->count++] = o;
    return tokens;
}

static int operands(struct invocation *cmd)
{
    const struct operand *spec = cmd->path.command->operands;
    if (!spec) return !cmd->argc;
    /* Reject the shape before converting individual values. */
    int n = 0;
    while (spec[n].name) ++n;
    if (!n) return !cmd->argc;
    const struct operand *last = &spec[n - 1];
    if (cmd->argc < n - last->optional ||
        cmd->argc - n + 1 > (last->repeat ? last->repeat : 1)) return 0;
    for (int i = 0; i < cmd->argc; ++i) if (!*cmd->argv[i]) return 0;
    for (int i = 0; i < n || i < cmd->argc; ++i) {
        const struct operand *a = i < n ? &spec[i] : last;
        if (a->parse && !a->parse(cmd, i)) return 0;
    }
    return 1;
}

static int storage(struct invocation *cmd, const struct command *group, size_t tokens)
{
    if (!group->size) return 1;
    if (tokens && group->per_token > (SIZE_MAX - group->size) / tokens) {
        errno = ENOMEM;
        return 0;
    }
    cmd->local = zoib::zeroed<std::byte>(group->size + tokens * group->per_token);
    return cmd->local != nullptr;
}

/* Check the complete grammar when generating the reference, not on every
 * invocation. Resolve names with the same lookup rules used by the parser. */
static int valid_options(const struct command *c, struct invocation *cmd)
{
    for (const struct option *o = c->options; o && o->name; ++o) {
        if (o->help != HelpMode::Execute ? (o->arg || o->parse) : !o->parse) return 0;
        if ((!o->summary && !o->choice) || (o->choice && !o->explain)) return 0;
        const char *names[] = { o->name, o->alias, nullptr };
        for (size_t i = 0; names[i]; ++i) {
            const char *word = names[i];
            if (!option_word(word) || !strcmp(word, "--") || help_token(cmd, word) != HelpMode::Execute ||
                lookup(c, word) != o || (c != &cmd_zoib && lookup(&cmd_zoib, word)) ||
                (c != &cmd_help && lookup(&cmd_help, word))) return 0;
        }
        const char *value = fallback(o);
        if (value && (!o->arg || !*value || !o->parse(cmd, o, value))) return 0;
    }
    return 1;
}

static int valid_command(const struct command *parent, const struct command *c)
{
    if (!*c->name || option_word(c->name) || (c->run && c->connected)) return 0;
    if (parent && parent != &cmd_zoib &&
        (c->children || c->size || c->per_token || c->check || c->service != Service::Session)) return 0;
    if (child_at(c, 0) ? c->operands != nullptr : !executable(c)) return 0;
    if (parent && c->audience != Audience::Hidden && (!c->summary || !*c->summary)) return 0;
    for (const struct operand *a = c->operands; a && a->name; ++a) {
        if (!*a->name || !a->summary || !*a->summary) return 0;
        if (a->repeat < 0 || ((a->repeat || a->optional) && a[1].name)) return 0;
    }
    if (c->options) {
        struct invocation cmd = { .path = { parent == &cmd_zoib ? nullptr : parent, c } };
        if (!storage(&cmd, cmd.path.family(), 1)) return 0;
        if (!valid_options(c, &cmd)) return 0;
    }
    const struct command *sub;
    for (size_t i = 0; (sub = child_at(c, i)); ++i) {
        for (size_t j = 0; j < i; ++j)
            if (!strcmp(child_at(c, j)->name, sub->name)) return 0;
        if (!valid_command(c, sub)) return 0;
    }
    return 1;
}

int check_commands(void)
{
    return valid_command(nullptr, &cmd_zoib);
}

/* Only tokens before the first operand can extend the path. Compact operands
 * in place without reordering. -- makes even help literal. */
static int parse(struct parser *p, int argc, char **argv)
{
    struct invocation *cmd = &p->cmd;
    cmd->path.command = &cmd_zoib;
    cmd->argv = argv;
    auto invalid = [&] { describe(stderr, cmd->path); return 2; };
    int literal = 0, help_at = 0;
    for (int i = 0; i < argc; ++i) {
        const char *word = argv[i];
        if (!literal && !strcmp(word, "--")) {
            literal = 1;
            continue;
        }
        if (!literal) {
            int flag = option_word(word);
            const struct option *o = flag ? find_option(cmd, word) : nullptr;
            HelpMode mode = o && !strchr(word, '=') ? o->help : help_token(cmd, word);
            if (mode != HelpMode::Execute) {
                if (mode == HelpMode::Help && !has_help(cmd->help, HelpMode::Help)) help_at = cmd->argc;
                cmd->help = (HelpMode)((int)cmd->help | (int)mode);
                continue;
            }
            if (flag) {
                int n = option(p, o, argc - i, argv + i);
                if (!n) return invalid();
                i += n - 1;
                continue;
            }
        }
        const struct command *c = cmd->path.command;
        const struct command *next = cmd->argc ? nullptr : child(c, word);
        if (!next) cmd->argv[cmd->argc++] = argv[i];
        else {
            if (c == &cmd_zoib) {
                if (!storage(cmd, next, argc)) {
                    perror("calloc");
                    return 1;
                }
            } else cmd->path.parent = c;
            cmd->path.command = next;
        }
    }
    const struct command *c = cmd->path.command;
    if (has_help(cmd->help, HelpMode::HelpAll)) {
        if (c != &cmd_zoib || cmd->argc) return invalid();
        return cmd_help.run(cmd);
    }
    if (cmd->help != HelpMode::Execute && cmd->argc && c->topic) return c->topic(cmd->argc, cmd->argv);
    if (cmd->argc && child_at(c, 0)) {
        if (c == &cmd_zoib) fprintf(stderr, "error: unknown command '%s'\n", cmd->argv[0]);
        else fprintf(stderr, "error: unknown command '%s %s'\n", c->name, cmd->argv[0]);
        return invalid();
    }
    if (cmd->help != HelpMode::Execute || !executable(c)) {
        if (cmd->argc > help_at) return invalid();
        return cmd_help.run(cmd);
    }
    const struct command *group = cmd->path.family();
    if (!defaults(p, &cmd_zoib) || !defaults(p, c) ||
        (group->check && !group->check(cmd)) || !operands(cmd)) return invalid();
    return c->connected ? device_run(cmd) : c->run(cmd);
}

int dispatch(int argc, char **argv)
{
    parser p{};
    if (argc) {
        p.seen = zoib::allocate<const struct option *>(argc);
        if (!p.seen) {
            perror("calloc");
            return 1;
        }
    }
    return parse(&p, argc, argv);
}
