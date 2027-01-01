#include "device.h"
#include "result.h"

static zoib_result print_package(void *ctx, const struct zoib_live_package *p)
{
    (void)ctx;
    return printf("%-8s %-8s %08x %6u bytes  crc %08x\n", p->name.text, p->kind.text,
                  p->base, p->size, p->crc) < 0 ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result status(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    zoib_session *s = d->session;
    struct zoib_status v;
    zoib_result rc = zoib_status(s, &v);
    if (rc != ZOIB_OK) return rc;
    if (printf("firmware %s, build ", v.version.text) < 0) return ZOIB_EIO;
    for (size_t i = 0; i < sizeof v.build_id; ++i) {
        if (printf("%02x", v.build_id[i]) < 0) return ZOIB_EIO;
    }
    if (printf(", runtime checksum %08x, arena [%08x, %08x), frames %u, errors %u, drops %u\n",
               v.runtime_checksum, v.arena_start, v.arena_end, v.frames, v.errors, v.drops) < 0) {
        return ZOIB_EIO;
    }
    rc = flush_output();
    return rc == ZOIB_OK ? zoib_packages(s, print_package, nullptr) : rc;
}

extern const struct command cmd_status = {
    .name = "status",
    .summary = "show firmware, counters and active packages",
    .brief = "show firmware, counters and packages",
    .connected = status,
};
