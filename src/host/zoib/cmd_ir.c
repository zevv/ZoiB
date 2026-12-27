#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "result.h"
#include "files.h"
#include "platform.h"
#include <stdlib.h>
#include <string.h>

static int filename(struct invocation *cmd, int index)
{
    const char *name = local_name(cmd->argv[index]), *p = name;
    while ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
           *p == '-' || *p == '_') ++p;
    if (p == name || p-name > 8 || strlen(p) != 4 || p[0] != '.' || (p[1] | 32) != 'z' ||
        (p[2] | 32) != 'i' || (p[3] | 32) != 'r') {
        fprintf(stderr, "ir: expected a short filename such as HALL.ZIR\n");
        return 0;
    }
    return 1;
}

static int compile(const struct invocation *cmd)
{
    const char *input = cmd->argv[0], *output = cmd->argv[1];
    struct zoib_blob src;
    zoib_result rc = load(input, ZOIB_IR_WAV_LIMIT, &src);
    if (rc != ZOIB_OK) return exit_code(rc);
    uint8_t *out = malloc(ZOIB_IR_FILE_LIMIT);
    size_t size = 0;
    struct zoib_ir_info info;
    rc = out ? zoib_ir_cook(&src, out, ZOIB_IR_FILE_LIMIT, &size, &info) : ZOIB_ENOMEM;
    free((void *)src.bytes);
    if (rc == ZOIB_OK) rc = save(output, out, size, 1);
    else diagnose(input, rc);
    free(out);
    if (rc != ZOIB_OK) return exit_code(rc);
    printf("%s: %zu bytes, %.2f s 48 kHz, gain %+.1f dB, from %u Hz %u ch %.2f s", output, size,
           info.length / 48000.0, info.gain, info.rate, info.channels, (double)info.frames / info.rate);
    if (info.knee)
        printf(", floor %.0f dB at %.2f s%s", info.floor, info.knee / 48000.0, info.cut ? ", cut" : "");
    printf("\n");
    return 0;
}

static const char notes[] =
    "8-192 kHz WAV, max 30 sec. \n"
    "Copy the result to \\ZOIB on your SD card.";
static const struct command children[] = {
    { .name = "compile", .run = compile, .detail = notes,
      .operands = (const struct operand[]){
          { .name = "<impulse.wav>" }, { "<file.ZIR>", .parse = filename }, {0} },
      .summary = "prepare a new IR file for SD" },
    {0}
};

const struct command cmd_ir = {
    .name = "ir", .summary = "compile impulse response", .notes = notes, .children = children,
};
