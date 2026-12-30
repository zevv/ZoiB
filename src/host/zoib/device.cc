#include "device.h"
#include "result.h"
#include "stream.h"

device::~device()
{
    if (patch) zoib_patch_destroy(patch);
    if (sd) zoib_sd_destroy(sd);
    zoib_destroy(session);
}

static zoib_result invoke(const invocation *cmd, const zoib_io &io, const stream &transport)
{
    const auto *c = cmd->path.command;
    auto service = cmd->path.parent ? cmd->path.parent->service : c->service;
    device d;
    zoib_result rc = zoib_create(&io, cmd->timeout, cmd->attempts, &d.session);
    if (rc == ZOIB_OK) {
        switch (service) {
        case Service::Session: break;
        case Service::SdCard: rc = zoib_sd_create(d.session, &d.sd); break;
        case Service::LivePatch: rc = zoib_patch_create(d.session, &d.patch); break;
        }
    }
    if (rc == ZOIB_OK) rc = c->connected(&d, cmd);
    if (rc != ZOIB_OK && d.where && rc != transport.reported) diagnose(d.where, rc);
    return rc;
}

int device_run(const invocation *cmd)
{
    stream transport{ .verbose = cmd->verbose };
    zoib_io io;
    zoib_result rc = stream_open(&transport, cmd->device, &io);
    if (rc != ZOIB_OK) return rc == ZOIB_EINVAL ? 2 : 1;
    rc = invoke(cmd, io, transport);
    zoib_result closed = stream_close(&transport);
    return exit_code(rc == ZOIB_OK ? closed : rc);
}
