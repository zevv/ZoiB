#define _POSIX_C_SOURCE 200809L
#include "result.h"
#include "usage.h"
#include "platform.h"
#include <stdlib.h>

const char root_usage[] = "zoib <command> [options] [args]";
const char global_title[] = "Global options";

static int device(struct invocation *cmd, const struct option *o, const char *value)
{
    (void)o;
    cmd->device = value;
    return 1;
}

static int verbose(struct invocation *cmd, const struct option *o, const char *value)
{
    (void)o;
    (void)value;
    cmd->verbose = 1;
    return 1;
}

static int channel(struct invocation *cmd, const struct option *o, const char *value)
{
    int n;
    if (!number(value, o->lo, o->hi, &n)) return 0;
    cmd->channel = n;
    return 1;
}

static int tries(struct invocation *cmd, const struct option *o, const char *value)
{
    int n;
    if (!number(value, o->lo, o->hi, &n)) return 0;
    cmd->attempts = n;
    return 1;
}

static int timeout(struct invocation *cmd, const struct option *o, const char *value)
{
    char *end;
    double ms = strtod(value, &end) * o->scale;
    if (*end || !(ms >= o->lo && ms <= o->hi)) return 0;
    cmd->timeout = (unsigned)ms;
    return 1;
}

static const struct option options[] = {
    { .name = "--dev", .arg = "<device>", .summary = MIDI_DEVICE,
      .alias = "-d", .env = "ZOIB_DEV", .parse = device },
    { .name = "--channel", .arg = "<n>", .summary = "Panel MIDI channel", .fallback = "1",
      .alias = "-c", .lo = 1, .hi = 16, .parse = channel },
    { .name = "--tries", .arg = "<n>", .summary = "Total attempts", .fallback = "5",
      .lo = 1, .hi = 1000, .parse = tries },
    { .name = "--timeout", .arg = "<seconds>", .summary = "Reply timeout", .fallback = "0.5",
      .alias = "-t",
      .lo = 1, .hi = 60000, .scale = 1000, .parse = timeout },
    { .name = "--help", .arg = nullptr, .summary = "show help",
      .alias = "-h", .help = HelpMode::Help },
    { .name = "--verbose", .arg = nullptr, .summary = "MIDI byte trace on stderr",
      .alias = "-v", .parse = verbose },
    {0}
};

extern const struct command cmd_ping, cmd_status, cmd_reset, cmd_install, cmd_metrics;
extern const struct command cmd_midi, cmd_sd, cmd_panel, cmd_patch, cmd_nam, cmd_ir, cmd_live, cmd_manual;

extern const struct command cmd_zoib = { .name = "zoib", .options = options };
const struct command *const commands[] = {
    &cmd_ping, &cmd_status, &cmd_reset, &cmd_install, &cmd_metrics,
    &cmd_midi, &cmd_sd, &cmd_panel, &cmd_patch, &cmd_nam, &cmd_ir,
#ifdef ZOIB_JACK
    &cmd_live,
#endif
    &cmd_help, &cmd_manual, nullptr
};

int main(int argc, char **argv)
{
    if (!platform_init()) {
        perror("platform_init");
        return 1;
    }
    int result = dispatch(argc - 1, argv + 1);
    if (flush_output() != ZOIB_OK && !result) {
        diagnose("stdout", ZOIB_EIO);
        return 1;
    }
    return result;
}
