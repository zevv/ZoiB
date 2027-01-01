#include "device.h"
#include "files.h"
#include "graph.h"
#include <stdlib.h>

static int topic(int argc, char **argv)
{
    const char *problem = nullptr;
    auto rc = patch_guide(nullptr, argc, argv, &problem);
    if (rc == ZOIB_OK) return 0;
    fprintf(stderr, "error: %s\n", problem ? problem : zoib_strerror(rc));
    return 2;
}

static zoib_result edit(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    return patch_session(d->patch, d->session);
}

static zoib_result get(struct device *d, const struct invocation *cmd)
{
    uint8_t bytes[ZOIB_PATCH_SIZE];
    zoib_result rc = zoib_patch_get(d->patch, bytes, sizeof bytes);
    if (rc != ZOIB_OK) return rc;
    d->where = nullptr;
    return save(cmd->argv[0], bytes, sizeof bytes, 0);
}

static zoib_result put(struct device *d, const struct invocation *cmd)
{
    input_file data;
    zoib_result rc = load(cmd->argv[0], ZOIB_PATCH_SIZE, &data);
    if (rc != ZOIB_OK) {
        d->where = nullptr;
        return rc;
    }
    return zoib_patch_put(d->patch, data.bytes.get(), data.size);
}

static const struct command children[] = {
    {
        .name = "get",
        .summary = "live patch to local 32768-byte file; overwrites target",
        .brief = "copy live patch to file; overwrites it",
        .operands = (const struct operand[]){
            { .name = "<file>", .summary = "Local output path. Includes unsaved edits." }, {0} },
        .connected = get,
    },
    {
        .name = "put",
        .summary = "trusted 32768-byte file to live patch; unsaved edits discarded, not saved",
        .brief = "replace live patch; unsaved edits lost",
        .operands = (const struct operand[]){
            { .name = "<file>", .summary = "Local ZOIA patch in SD card format (.bin)." }, {0} },
        .connected = put,
    },
    {0}
};

extern const struct command cmd_patch = {
    .name = "patch",
    .summary = "edit the live patch",
    .notes = "stdin: commands; stdout: patch events\n"
             "Offline: zoib help patch commands",
    .children = children,
    .topic = topic,
    .service = Service::LivePatch,
    .connected = edit,
};
