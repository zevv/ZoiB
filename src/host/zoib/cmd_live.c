#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "platform.h"
#include <limits.h>

struct input {
    struct live_args live;
    struct live_setting settings[];
};

static int list(const struct invocation *cmd)
{
    (void)cmd;
    return live_list();
}

static int fid(struct invocation *cmd, int index)
{
    struct input *input = cmd->local;
    return number(cmd->argv[index], 0, INT_MAX, &input->live.fid);
}

enum { BACKEND, NAME, OPTION, KNOB };
static int parse(struct invocation *, const struct option *, const char *);

static const struct option options[] = {
    [BACKEND] = { "--backend", "<name>", "Audio backend", "jack", .alias = "-b", .parse = parse },
    [NAME] = { "--name", "<name>", "Audio client name", .alias = "-n", .parse = parse },
    [OPTION] = { "--option", "<index>=<n>", "Module option", .alias = "-o", .repeat = 1, .parse = parse },
    [KNOB] = { "--knob", "<index>=<n>", "Initial knob value, 0..65535",
               .alias = "-k", .repeat = 1, .parse = parse },
    {0}
};

static int parse(struct invocation *cmd, const struct option *o, const char *value)
{
    struct input *input = cmd->local;
    struct live_args *live = &input->live;
    if (o == &options[BACKEND]) {
        live->backend = live_backend(value);
        return live->backend != NULL;
    }
    if (o == &options[NAME]) {
        live->name = value;
        return 1;
    }
    live->settings = input->settings;
    if (!live_setting(value, o == &options[KNOB], &live->settings[live->count])) return 0;
    ++live->count;
    return 1;
}

static int run(const struct invocation *cmd)
{
    const struct input *input = cmd->local;
    return live_run(&input->live);
}

static const struct command children[] = {
    { .name = "list", .run = list, .summary = "function IDs, options and jacks" },
    { .name = "run", .run = run, .options = options, .summary = "single module at 48 kHz",
      .operands = (const struct operand[]){ { "<fid>", .parse = fid }, {0} },
      .detail = "stdin: knob <index>=<n>, quit", .todo = "TODO: FID and index selection" },
    {0}
};

const struct command cmd_live = {
    .name = "live", .summary = "native DSP modules", .audience = DEVELOPER,
    .size = sizeof(struct input), .per_token = sizeof(struct live_setting), .children = children,
};
