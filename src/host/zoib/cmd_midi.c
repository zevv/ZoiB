#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "platform.h"
#include "stream.h"

struct midi_args { zoib_result (*list)(void); };

static int backend(struct invocation *cmd, int index)
{
    struct midi_args *args = cmd->local;
    const char *name = index < cmd->argc ? cmd->argv[index] : MIDI_DEFAULT;
    if (!strcmp(name, "raw")) args->list = raw_midi_list;
    else if (!strcmp(name, "jack")) args->list = jack_midi_list;
    else {
        fprintf(stderr, "error: unknown MIDI backend '%s'\n", name);
        return 0;
    }
    return 1;
}

static int list(const struct invocation *cmd)
{
    const struct midi_args *args = cmd->local;
    return args->list() == ZOIB_OK ? 0 : 1;
}

static const char notes[] =
    "Raw MIDI uses the first listed device unless --dev or ZOIB_DEV is set.\n"
    "JACK device order: pedal output, pedal input";
static const struct command children[] = {
    { .name = "list", .run = list, .detail = notes,
      .operands = (const struct operand[]){ { "raw|jack", .optional = 1, .parse = backend }, {0} },
      .summary = "MIDI sources and destinations (default: " MIDI_DEFAULT ")" },
    {0}
};

const struct command cmd_midi = {
    .name = "midi", .summary = "MIDI ports", .notes = notes,
    .size = sizeof(struct midi_args), .children = children,
};
