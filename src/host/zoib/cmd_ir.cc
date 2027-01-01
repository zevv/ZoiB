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
    "Copy the result to /ZOIB on your SD card.";
static const struct command children[] = {
    {
        .name = "compile",
        .summary = "prepare a new IR file for SD",
        .operands = (const struct operand[]){
            { .name = "<impulse.wav>", .summary = "Path to the local WAV impulse response." },
            { .name = "<file.ZIR>", .summary = "New local output file with a .ZIR extension.", .parse = filename },
            {0} },
        .run = compile,
    },
    {0}
};

extern const struct command cmd_ir = {
    .name = "ir", .summary = "impulse responses", .notes = notes, .children = children,
};
