#ifndef ZOIB_CLI_USAGE_H
#define ZOIB_CLI_USAGE_H
#include "commands.h"

enum class Layout { Terminal, Markdown };
extern const char root_usage[], help_usage[], global_title[];
HelpMode help_token(const struct invocation *, const char *word);
void usage(FILE *, const struct path &, Layout);
void option_help(FILE *, const struct path &, Layout);
void section(const char *title);
void all_commands(Layout);
void describe(FILE *, const struct path *);
#endif
