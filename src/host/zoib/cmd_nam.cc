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
    "Copy the result to \\ZOIB on your SD card.";
static const struct command children[] = {
    {
        .name = "compile",
        .summary = "prepare a new A2-Lite file for SD",
        .detail = notes,
        .operands = (const struct operand[]){
          { .name = "<capture.nam>" }, { .name = "<file.ZNA>", .parse = filename }, {0} },
        .run = compile,
    },
    {0}
};

extern const struct command cmd_nam = {
    .name = "nam", .summary = "compile A2-Lite model", .notes = notes, .children = children,
};
