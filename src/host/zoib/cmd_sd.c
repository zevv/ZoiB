#define _POSIX_C_SOURCE 200809L
#include "device.h"
#include "files.h"
#include "platform.h"
#include "wire/sdmidi.h"
#include <stdlib.h>

struct sd_args { const char *name; };

static int check(const struct invocation *cmd)
{
    return cmd->timeout <= 500;
}

/* Reads take a long name (zname.h). */
static int read_name(struct invocation *cmd, int index)
{
    struct sd_args *args = cmd->local;
    const char *text = cmd->argv[index];
    size_t len = strlen(text);
    if (len >= ZSD_NAME_SIZE || !zname_ok(text, len)) return 0;
    args->name = text;
    return 1;
}

/* Writes keep 8.3. */
static int write_name(struct invocation *cmd, int index)
{
    struct sd_args *args = cmd->local;
    const char *text = index < cmd->argc ? cmd->argv[index] : local_name(cmd->argv[0]);
    char normalized[ZSD_NAME_SIZE];
    size_t len = strlen(text);
    if (len >= sizeof normalized || !short_name_ok((const uint8_t *)text, len, normalized)) return 0;
    args->name = text;
    return 1;
}

static zoib_result transfer(zoib_result rc, size_t transferred)
{
    if (rc == ZOIB_OK) printf("%zu bytes transferred\n", transferred);
    else if (transferred) fprintf(stderr, "%zu bytes confirmed before failure\n", transferred);
    return rc;
}

static zoib_result entry(void *ctx, const struct zoib_file *file)
{
    (void)ctx;
    return printf("%-12s %8u\n", file->name.text, file->size) < 0 ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result list(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    return zoib_sd_list(d->sd, entry, NULL);
}

static zoib_result info(struct device *d, const struct invocation *cmd)
{
    const struct sd_args *args = cmd->local;
    struct zoib_file file;
    zoib_result rc = zoib_sd_stat(d->sd, args->name, &file);
    if (rc == ZOIB_OK && printf("%s: %u bytes\n", file.name.text, file.size) < 0) return ZOIB_EIO;
    return rc;
}

static zoib_result get(struct device *d, const struct invocation *cmd)
{
    const struct sd_args *args = cmd->local;
    uint8_t *bytes = malloc(ZOIB_SD_LIMIT);
    if (!bytes) return ZOIB_ENOMEM;
    size_t transferred = 0;
    zoib_result rc = zoib_sd_get(d->sd, args->name, bytes, ZOIB_SD_LIMIT, &transferred);
    if (rc == ZOIB_OK) {
        rc = save(cmd->argv[1], bytes, transferred, 1);
        if (rc != ZOIB_OK) d->where = NULL;
    }
    free(bytes);
    return transfer(rc, transferred);
}

static zoib_result put(struct device *d, const struct invocation *cmd)
{
    const struct sd_args *args = cmd->local;
    struct zoib_blob data;
    zoib_result rc = load(cmd->argv[0], ZOIB_SD_LIMIT, &data);
    if (rc != ZOIB_OK) {
        d->where = NULL;
        return rc;
    }
    size_t transferred = 0;
    rc = zoib_sd_put(d->sd, args->name, data.bytes, data.size, 1, &transferred);
    free((void *)data.bytes);
    return transfer(rc, transferred);
}

static const char notes[] = "8.3 filenames; reply timeout <= 0.5 s";
static const struct command children[] = {
    { .name = "ls", .connected = list, .summary = "filenames and sizes", .detail = notes },
    { .name = "stat", .connected = info, .summary = "file size", .detail = notes,
      .operands = (const struct operand[]){ { "<name>", .parse = read_name }, {0} } },
    { .name = "get", .connected = get, .summary = "SD file to local file", .detail = notes,
      .operands = (const struct operand[]){ { "<name>", .parse = read_name }, { .name = "<file>" }, {0} } },
    { .name = "put", .connected = put, .summary = "local file to SD file", .detail = notes,
      .operands = (const struct operand[]){
          { .name = "<file>" }, { "<name>", .optional = 1, .parse = write_name }, {0} } },
    {0}
};

const struct command cmd_sd = {
    .name = "sd", .summary = "SD files in /zoib", .notes = notes,
    .size = sizeof(struct sd_args), .service = SD_CARD, .check = check, .children = children,
};
