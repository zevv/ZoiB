/* Command vocabulary, offline help and argument shape checks. */
#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "platform.h"
#include "graph.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>

enum audience { REGULAR, DEVELOPER };

static const struct group_info {
    enum audience audience;
    const char *name, *summary, *notes;
} groups[] = {
    [PING]   = { REGULAR, "ping", "monitor connectivity", NULL },
    [STATUS] = { REGULAR, "status", "firmware, counters and active packages", NULL },
    [RESET]  = { REGULAR, "reset", "", NULL },
    [INSTALL] = { REGULAR, "install", "ZPK installation in RAM until reboot",
        "ZPKs execute native code. Providers precede consumers.\n"
        "Files are installed in order, with each success reported before reading the next. No batch rollback." },
    [NAM]    = { REGULAR, "nam", "compile A2-Lite captures locally (no MIDI)",
        "48 kHz A2-Lite or a container with one Lite model. Output: 1-8 letters, digits, _ or - plus .ZNA.\n"
        "Copy the result to /ZOIB/ or use zoib sd put. No automatic gain adjustment." },
    [SD]     = { REGULAR, "sd", "SD files in /zoib",
        "8.3 filenames; reply timeout <= 0.5 s" },
    [PATCH]  = { REGULAR, "patch", "live editing and transfer; see zoib help patch for the editor and modules", NULL },
    [PANEL]  = { REGULAR, "panel", "front panel",
        "keys: 0..39, shift, back, page-left, page-right, encoder-push, stomp-left, stomp-middle, stomp-right\n"
        "gestures: unacknowledged MIDI CC; shift precedes other keys" },
    [MIDI]   = { REGULAR, "midi", "MIDI ports",
        "Raw MIDI uses the first listed device unless --dev or ZOIB_DEV is set.\n"
        "JACK device order: pedal output, pedal input" },
    [LIVE]   = { DEVELOPER, "live", "native DSP modules", NULL },
};

/* Counts exclude the command path. */
static const struct command commands[] = {
    { PING,   "", "", "monitor request and reply", 0, 0, NULL },
    { STATUS, "", "", "firmware, counters and active packages", 0, 0, NULL },
    { RESET,  "", "", "", 0, 0, NULL },
    { INSTALL, "", "<file>...", "ZPK installation in RAM until reboot", 1, INT_MAX, NULL },
    { NAM, "compile", "<capture.nam> <file.ZNA>", "prepare a new A2-Lite file for SD", 2, 2, NULL },
    { SD, "ls", "", "filenames and sizes", 0, 0, NULL },
    { SD, "stat", "<name>", "file size", 1, 1, NULL },
    { SD, "get", "<name> <file>", "SD file to new local file", 2, 2, NULL },
    { SD, "put", "<file> [<name>]", "local file to SD; existing target truncated", 1, 2, NULL },
    { PATCH, "get", "<file>", "live patch to local 32768-byte file; overwrites target", 1, 1, NULL },
    { PATCH, "put", "<file>", "trusted 32768-byte file to live patch; unsaved edits discarded, not saved", 1, 1, NULL },
    { PATCH, "", "", "stdin: commands; stdout: patch events", 0, 0, patch_help },
    { PANEL, "", "", "", 0, 0, NULL },
    { PANEL, "state", "", "LEDs and handlers (requires panel.zpk)", 0, 0, NULL },
    { PANEL, "press", "<key>...", "chord press, reverse-order release", 1, 48, NULL },
    { PANEL, "down", "<key>", "key held until 'up'", 1, 1, NULL },
    { PANEL, "up", "<key>", "key release", 1, 1, NULL },
    { PANEL, "turn", "<detents>", "encoder rotation (-64..63)", 1, 1, NULL },
    { PANEL, "stomp", "left|middle|right", "footswitch press and release", 1, 1, NULL },
    { PANEL, "bypass", "engage|bypass|toggle", "bypass state change", 1, 1, NULL },
    { MIDI, "list", "[raw|jack]", "MIDI sources and destinations (default: " MIDI_DEFAULT ")", 0, 1, NULL },
    { LIVE, "list", "", "function IDs, options and jacks", 0, 0, NULL },
    { LIVE, "run", "[<options>] <fid>", "single module at 48 kHz", 1, INT_MAX, NULL },
};

static void overview(void)
{
    puts("usage: zoib [<options>] <command> [<args>]\n"
         "   or: zoib help [--all | <command> [<subcommand>]]\n");
    for (size_t i = 0; i < sizeof groups / sizeof *groups; ++i) {
        if (groups[i].audience == REGULAR) {
            printf("   %-10s %s\n", groups[i].name, groups[i].summary);
        }
    }
    puts("\nGlobal options (before the command)\n"
         "    --dev <device>       " MIDI_FORMAT " (ZOIB_DEV; default: first raw port)\n"
         "    --channel <n>        Panel MIDI channel, 1..16 (default: 1)\n"
         "    --tries <n>          Total attempts, 1..1000 (default: 5)\n"
         "    --timeout <seconds>  Reply timeout, 0.001..60 (default: 0.5)\n"
         "    -v, --verbose        MIDI byte trace on stderr");
}

static void usage(FILE *out, const struct command *c)
{
    fprintf(out, "usage: zoib %s", groups[c->group].name);
    if (*c->verb) {
        fprintf(out, " %s", c->verb);
    }
    if (*c->args) {
        fprintf(out, " %s", c->args);
    }
    fputc('\n', out);
}

static void describe(enum group group, const struct command *c)
{
    const struct group_info *g = &groups[group];
    if (c) {
        usage(stdout, c);
        printf("\n%s\n", c->summary);
    } else {
        printf("usage: zoib %s <command> [<args>]\n\n%s:\n\n", g->name, g->summary);
        for (size_t i = 0; i < sizeof commands / sizeof *commands; ++i) {
            if (commands[i].group == group && *commands[i].verb) {
                printf("   %-12s %s\n", commands[i].verb, commands[i].summary);
            }
        }
    }
    if (g->notes) {
        printf("\n%s\n", g->notes);
    }
    if (c && c->help) {
        c->help();
    }
    if (group == LIVE && c && !strcmp(c->verb, "run")) {
        puts("\n    --backend <name>       Audio backend (default: jack)\n"
             "    --name <name>          Audio client name\n"
             "    --option <index>=<n>   Module option (repeatable)\n"
             "    --knob <index>=<n>     Initial knob value, 0..65535 (repeatable)\n"
             "\nstdin: knob <index>=<n>, quit");
    }
}

static int help_flag(const char *s)
{
    return !strcmp(s, "-h") || !strcmp(s, "--help");
}

int resolve(int argc, char **argv, const struct command **out)
{
    *out = NULL;
    int help = argc && (!strcmp(argv[0], "help") || help_flag(argv[0]));
    if (help) {
        ++argv;
        --argc;
    }
    if (!argc) {
        overview();
        return 0;
    }
    if (argc == 1 && (!strcmp(argv[0], "--help-all") ||
                      (help && (!strcmp(argv[0], "--all") || !strcmp(argv[0], "-a"))))) {
        for (enum audience section = REGULAR; section <= DEVELOPER; ++section) {
            puts(section == DEVELOPER ? "\nDeveloper commands:" : "Commands:");
            for (size_t i = 0; i < sizeof commands / sizeof *commands; ++i) {
                if (groups[commands[i].group].audience == section) {
                    usage(stdout, &commands[i]);
                }
            }
        }
        puts("\nPatch session audio: zoib help patch audio");
        return 0;
    }
    enum group group = PING;
    while (group < sizeof groups / sizeof *groups && strcmp(argv[0], groups[group].name)) {
        ++group;
    }
    if (group == sizeof groups / sizeof *groups) {
        fprintf(stderr, "error: unknown command '%s'\n", argv[0]);
        return 2;
    }
    --argc;
    ++argv;
    if (group == PATCH && argc && !help && (help_flag(argv[0]) || !strcmp(argv[0], "help"))) {
        help = 1;
        --argc;
        ++argv;
    }
    for (int i = 0; i < argc; ++i) {
        if (help_flag(argv[i])) {
            argc = i;
            help = 1;
            break;
        }
    }
    const struct command *c = NULL;
    for (size_t i = 0; i < sizeof commands / sizeof *commands; ++i) {
        const struct command *item = &commands[i];
        if (item->group != group) continue;
        if (*item->verb) {
            if (!argc || strcmp(argv[0], item->verb)) continue;
        } else if ((group == PATCH && argc) || (group == PANEL && (argc || help))) {
            continue;
        }
        c = item;
        break;
    }
    if (!c) {
        if (group == PATCH && help && argc) {
            const char *problem;
            if (patch_guide(NULL, argc, argv, &problem) != ZOIB_OK) {
                fprintf(stderr, "error: %s\n", problem);
                return 2;
            }
            return 0;
        }
        if (argc) {
            fprintf(stderr, "error: unknown %s command '%s'\n", groups[group].name, argv[0]);
            return 2;
        }
        if (!help) {
            fprintf(stderr, "error: missing %s command\n", groups[group].name);
            return 2;
        }
        describe(group, NULL);
        return 0;
    }
    if (*c->verb) {
        --argc;
        ++argv;
    }
    if (help) {
        describe(group, c);
        return 0;
    }
    if (group != LIVE) {
        for (int i = 0; i < argc; ++i) {
            if (!strncmp(argv[i], "--", 2)) {
                fprintf(stderr, "error: unknown or misplaced option: %s\n", argv[i]);
                return 2;
            }
        }
    }
    if (argc < c->min || argc > c->max) {
        usage(stderr, c);
        return 2;
    }
    *out = c;
    return 0;
}
