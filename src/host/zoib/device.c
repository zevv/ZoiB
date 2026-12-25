#include "device.h"
#include "result.h"
#include "stream.h"

int device_run(const struct invocation *cmd)
{
    const struct command *c = cmd->path.command;
    enum service service = cmd->path.parent ? cmd->path.parent->service : c->service;
    struct stream stream = { .verbose = cmd->verbose };
    struct device d = { .where = "error" };
    struct zoib_io io;
    zoib_result rc = stream_open(&stream, cmd->device, &io);
    if (rc != ZOIB_OK) return rc == ZOIB_EINVAL ? 2 : 1;
    rc = zoib_create(&io, cmd->timeout, cmd->attempts, &d.session);
    if (rc == ZOIB_OK) {
        switch (service) {
        case SESSION: break;
        case SD_CARD: rc = zoib_sd_create(d.session, &d.sd); break;
        case LIVE_PATCH: rc = zoib_patch_create(d.session, &d.patch); break;
        }
    }
    if (rc == ZOIB_OK) rc = c->connected(&d, cmd);
    if (rc != ZOIB_OK && d.where && rc != stream.reported) diagnose(d.where, rc);
    if (d.patch) zoib_patch_destroy(d.patch);
    if (d.sd) zoib_sd_destroy(d.sd);
    zoib_destroy(d.session);
    zoib_result closed = stream_close(&stream);
    return exit_code(rc == ZOIB_OK ? closed : rc);
}
