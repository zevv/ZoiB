#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "platform.h"
#include <limits.h>

// The parser reserves one setting per token directly after the fixed arguments.
static_assert(sizeof(live_args) % alignof(struct live_setting) == 0);

static int list(const struct invocation *cmd)
{
    (void)cmd;
    return live_list();
}

static int fid(struct invocation *cmd, int index)
{
    return number(cmd->argv[index], 0, INT_MAX, &cmd->args<live_args>()->fid);
}

enum { BACKEND, NAME, OPTION, KNOB };
static int parse(struct invocation *, const struct option *, const char *);

static const struct option options[] = {
    [BACKEND] = { .name = "--backend", .arg = "<name>", .summary = "Audio backend", .fallback = "jack",
      .alias = "-b", .parse = parse },
    [NAME] = { .name = "--name", .arg = "<name>", .summary = "Audio client name",
      .alias = "-n", .parse = parse },
    [OPTION] = { .name = "--option", .arg = "<index>=<n>", .summary = "Module option",
      .alias = "-o", .repeat = 1, .parse = parse },
    [KNOB] = { .name = "--knob", .arg = "<index>=<n>", .summary = "Initial knob value, 0..65535",
      .alias = "-k", .repeat = 1, .parse = parse },
    [KNOB + 1] = {0}
};

static int parse(struct invocation *cmd, const struct option *o, const char *value)
{
    auto *live = cmd->args<live_args>();
    if (o == &options[BACKEND]) {
        live->backend = live_backend(value);
        return live->backend != nullptr;
    }
    if (o == &options[NAME]) {
        live->name = value;
        return 1;
    }
    live->settings = (struct live_setting *)(cmd->local.get() + sizeof(live_args));
    if (!live_setting(value, o == &options[KNOB], &live->settings[live->count])) return 0;
    ++live->count;
    return 1;
}

static int run(const struct invocation *cmd)
{
    return live_run(cmd->args<live_args>());
}

static const struct command children[] = {
    {
        .name = "list",
        .summary = "function IDs, options and jacks",
        .run = list,
    },
    {
        .name = "run",
        .summary = "single module at 48 kHz",
        .detail = "stdin: knob <index>=<n>, quit",
        .todo = "TODO: FID and index selection",
        .options = options,
        .operands = (const struct operand[]){ { .name = "<fid>", .parse = fid }, {0} },
        .run = run,
    },
    {0}
};

extern const struct command cmd_live = {
    .name = "live",
    .summary = "native DSP modules",
    .audience = DEVELOPER,
    .children = children,
    .size = sizeof(live_args),
    .per_token = sizeof(struct live_setting),
};
