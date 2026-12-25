#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "result.h"
#include "files.h"
#include "nam.h"
#include "platform.h"
#include <stdlib.h>

static int filename(struct invocation *cmd, int index)
{
    const char *why = nam_filename(local_name(cmd->argv[index]));
    if (why) fprintf(stderr, "nam: %s\n", why);
    return !why;
}

static int compile(const struct invocation *cmd)
{
    const char *input = cmd->argv[0], *output = cmd->argv[1];
    struct zoib_blob src;
    zoib_result rc = load(input, NAM_INPUT_LIMIT, &src);
    if (rc != ZOIB_OK) return exit_code(rc);
    struct nam_output out;
    const char *why = nam_compile(src.bytes, src.size, &out);
    free((void *)src.bytes);
    if (why) {
        fprintf(stderr, "nam: %s\n", why);
        return 1;
    }
    rc = save(output, out.bytes, sizeof out.bytes, 1);
    if (rc != ZOIB_OK) return exit_code(rc);
    printf("%s: %zu bytes, A2-Lite 48 kHz, probe SNR %.1f dB, %u internal clips\n",
           output, sizeof out.bytes, out.snr, out.clips);
    return 0;
}

static const char notes[] =
    "48 kHz A2-Lite or a container with one Lite model. \n"
    "Copy the result to \\ZOIB on your SD card.";
static const struct command children[] = {
    { .name = "compile", .run = compile, .detail = notes,
      .operands = (const struct operand[]){
          { .name = "<capture.nam>" }, { "<file.ZNA>", .parse = filename }, {0} },
      .summary = "prepare a new A2-Lite file for SD" },
    {0}
};

const struct command cmd_nam = {
    .name = "nam", .summary = "compile A2-Lite model", .notes = notes, .children = children,
};
