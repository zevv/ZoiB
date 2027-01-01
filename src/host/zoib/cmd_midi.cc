#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "platform.h"
#include "stream.h"

struct midi_args { zoib_result (*list)(void); };

static int backend(struct invocation *cmd, int index)
{
    auto *args = cmd->args<midi_args>();
    const char *name = index < cmd->argc ? cmd->argv[index] : MIDI_DEFAULT;
    for (const struct midi_backend *b = midi_backends; b->name; ++b) {
        if (!strcmp(name, b->name)) {
            args->list = b->list;
            return 1;
        }
    }
    fprintf(stderr, "error: unknown MIDI backend '%s'\n", name);
    return 0;
}

static int list(const struct invocation *cmd)
{
    auto *args = cmd->args<midi_args>();
    return args->list() == ZOIB_OK ? 0 : 1;
}

static const struct command children[] = {
    {
        .name = "list",
        .summary = "list MIDI sources and destinations",
        .operands = (const struct operand[]){
            { .name = MIDI_BACKENDS, .summary = "MIDI backend (default: " MIDI_DEFAULT ").",
              .optional = 1, .parse = backend }, {0} },
        .run = list,
    },
    {0}
};

extern const struct command cmd_midi = {
    .name = "midi",
    .summary = "MIDI ports",
    .notes = MIDI_NOTES,
    .children = children,
    .size = sizeof(struct midi_args),
};
