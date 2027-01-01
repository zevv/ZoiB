#include "device.h"

static zoib_result print_metric(void *ctx, const struct zoib_metric *m)
{
    (void)ctx;
    int n = m->instance ? printf("%s.%s %u %u:%u %s\n", m->package.text, m->name.text, m->module, m->page,
                                 m->cell, m->value.text)
                        : printf("%s.%s %s\n", m->package.text, m->name.text, m->value.text);
    return n < 0 ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result metrics(struct device *d, const struct invocation *cmd)
{
    return zoib_metrics(d->session, cmd->argc ? cmd->argv[0] : nullptr, print_metric, nullptr);
}

extern const struct command cmd_metrics = {
    .name = "metrics",
    .summary = "show package metrics",
    .operands = (const struct operand[]){
        { .name = "<filter>", .summary = "Case-insensitive substring of PACKAGE.name.", .optional = 1 }, {0} },
    .connected = metrics,
};
