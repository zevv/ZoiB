#include "asset.h"

static int filename(struct invocation *cmd, int index)
{
    return asset_filename(ZOIB_ASSET_IR, "HALL.ZIR", cmd, index);
}

static int compile(const struct invocation *cmd)
{
    return asset_compile(ZOIB_ASSET_IR, cmd);
}

static const char notes[] =
    "8-192 kHz WAV, max 30 sec. \n"
    "Copy the result to \\ZOIB on your SD card.";
static const struct command children[] = {
    {
        .name = "compile",
        .summary = "prepare a new IR file for SD",
        .detail = notes,
        .operands = (const struct operand[]){
          { .name = "<impulse.wav>" }, { .name = "<file.ZIR>", .parse = filename }, {0} },
        .run = compile,
    },
    {0}
};

extern const struct command cmd_ir = {
    .name = "ir", .summary = "compile impulse response", .notes = notes, .children = children,
};
