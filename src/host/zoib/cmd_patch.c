#include "device.h"
#include "files.h"
#include "graph.h"
#include <stdlib.h>

static int topic(int argc, char **argv)
{
    const char *problem;
    if (patch_guide(NULL, argc, argv, &problem) == ZOIB_OK) return 0;
    fprintf(stderr, "error: %s\n", problem);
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
    d->where = NULL;
    return save(cmd->argv[0], bytes, sizeof bytes, 0);
}

static zoib_result put(struct device *d, const struct invocation *cmd)
{
    struct zoib_blob data;
    zoib_result rc = load(cmd->argv[0], ZOIB_PATCH_SIZE, &data);
    if (rc != ZOIB_OK) {
        d->where = NULL;
        return rc;
    }
    rc = zoib_patch_put(d->patch, data.bytes, data.size);
    free((void *)data.bytes);
    return rc;
}

static const struct operand file[] = { { .name = "<file>" }, {0} };
static const struct command children[] = {
    { .name = "get", .connected = get, .operands = file,
      .summary = "live patch to local 32768-byte file; overwrites target" },
    { .name = "put", .connected = put, .operands = file,
      .summary = "trusted 32768-byte file to live patch; unsaved edits discarded, not saved" },
    {0}
};

const struct command cmd_patch = {
    .name = "patch", .connected = edit, .service = LIVE_PATCH, .topic = topic,
    .summary = "stdin: commands; stdout: patch events",
    .notes = "Offline: zoib help patch commands",
    .brief = "live editing and transfer; see zoib help patch for the editor and modules",
    .children = children,
};
