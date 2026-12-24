#ifndef ZOIB_CLI_COMMANDS_H
#define ZOIB_CLI_COMMANDS_H

enum group { PING, STATUS, RESET, INSTALL, SD, PATCH, PANEL, MIDI, NAM, LIVE };
struct command {
    enum group group;
    const char *verb, *args, *summary;
    int min, max;
    void (*help)(void);
};

/* Resolve the command or handle help before opening any transport. */
int resolve(int argc, char **argv, const struct command **out);
#endif
