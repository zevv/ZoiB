#include "asset.h"

static int filename(struct invocation *cmd, int index)
{
    return asset_filename(ZOIB_ASSET_NAM, "MODEL.ZNA", cmd, index);
}

static int compile(const struct invocation *cmd)
{
    return asset_compile(ZOIB_ASSET_NAM, cmd);
}

static const char notes[] =
    "48 kHz A2-Lite or a container with one Lite model. \n"
    "Copy the result to /ZOIB on your SD card.";
static const struct command children[] = {
    {
        .name = "compile",
        .summary = "prepare a new A2-Lite file for SD",
        .operands = (const struct operand[]){
            { .name = "<capture.nam>", .summary = "Path to the local Neural Amp Modeler capture." },
            { .name = "<file.ZNA>", .summary = "New local output file with a .ZNA extension.", .parse = filename },
            {0} },
        .run = compile,
    },
    {0}
};

extern const struct command cmd_nam = {
    .name = "nam", .summary = "A2-Lite models", .notes = notes, .children = children,
};
