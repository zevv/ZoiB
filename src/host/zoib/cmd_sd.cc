#define _POSIX_C_SOURCE 200809L
#include "device.h"
#include "files.h"
#include "platform.h"
#include "zname.h"
#include <stdlib.h>

struct sd_args { const char *name; };

static int check(const struct invocation *cmd)
{
    return cmd->timeout <= 500;
}

/* An SD name (zname.h). Only put may omit it: the local file name. */
static int sd_name(struct invocation *cmd, int index)
{
    auto *args = cmd->args<sd_args>();
    const char *text = index < cmd->argc ? cmd->argv[index] : local_name(cmd->argv[0]);
    if (!zname_ok(text, zname_length(text))) return 0;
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
    return zoib_sd_list(d->sd, entry, nullptr);
}

static zoib_result info(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<sd_args>();
    struct zoib_file file;
    zoib_result rc = zoib_sd_stat(d->sd, args->name, &file);
    if (rc == ZOIB_OK && printf("%s: %u bytes\n", file.name.text, file.size) < 0) return ZOIB_EIO;
    return rc;
}

static zoib_result get(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<sd_args>();
    auto bytes = zoib::allocate<uint8_t>(ZOIB_SD_LIMIT);
    if (!bytes) return ZOIB_ENOMEM;
    size_t transferred = 0;
    zoib_result rc = zoib_sd_get(d->sd, args->name, bytes.get(), ZOIB_SD_LIMIT, &transferred);
    if (rc == ZOIB_OK) {
        rc = save(cmd->argv[1], bytes.get(), transferred, 1);
        if (rc != ZOIB_OK) d->where = nullptr;
    }
    return transfer(rc, transferred);
}

static zoib_result put(struct device *d, const struct invocation *cmd)
{
    auto *args = cmd->args<sd_args>();
    input_file data;
    zoib_result rc = load(cmd->argv[0], ZOIB_SD_LIMIT, &data);
    if (rc != ZOIB_OK) {
        d->where = nullptr;
        return rc;
    }
    size_t transferred = 0;
    rc = zoib_sd_put(d->sd, args->name, data.bytes.get(), data.size, 1, &transferred);
    return transfer(rc, transferred);
}

static zoib_result erase(struct device *d, const struct invocation *cmd)
{
    return zoib_sd_remove(d->sd, cmd->args<sd_args>()->name);
}

static const char notes[] = "names up to 63 ASCII characters; reply timeout <= 0.5 s";
static constexpr struct operand card_name = {
    .name = "<name>", .summary = "Filename in /ZOIB on the SD card, without the path.", .parse = sd_name,
};
static const struct operand card_file[] = { card_name, {0} };
static const struct operand get_args[] = {
    card_name,
    { .name = "<file>", .summary = "Local destination path. Must not already exist." },
    {0}
};
static const struct command children[] = {
    {
        .name = "ls",
        .summary = "list SD filenames and sizes",
        .connected = list,
    },
    {
        .name = "stat",
        .summary = "show SD file size",
        .operands = card_file,
        .connected = info,
    },
    {
        .name = "get",
        .summary = "copy an SD file to a local file",
        .operands = get_args,
        .connected = get,
    },
    {
        .name = "put",
        .summary = "copy a local file to the SD card",
        .operands = (const struct operand[]){
            { .name = "<file>", .summary = "Local source file." },
            { .name = "<name>", .summary = "Filename in /ZOIB (default: local filename). Overwrites any existing file.",
              .optional = 1, .parse = sd_name }, {0} },
        .connected = put,
    },
    {
        .name = "rm",
        .summary = "delete SD file",
        .operands = card_file,
        .connected = erase,
    },
    {0}
};

extern const struct command cmd_sd = {
    .name = "sd",
    .summary = "SD files in /ZOIB",
    .notes = notes,
    .children = children,
    .size = sizeof(struct sd_args),
    .service = Service::SdCard,
    .check = check,
};
