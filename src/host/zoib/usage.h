#ifndef ZOIB_CLI_USAGE_H
#define ZOIB_CLI_USAGE_H
#include "commands.h"

enum layout { TERMINAL, MARKDOWN };
extern const char root_usage[], help_usage[], global_title[];
enum help_mode help_token(const struct invocation *, const char *word);
void synopsis(FILE *, const struct command *);
void usage(FILE *, const struct path *, enum layout);
void option_help(FILE *, const struct command *, enum layout);
void section(const char *title);
void all_commands(enum layout);
void describe(FILE *, const struct path *);
#endif
