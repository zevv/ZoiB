#ifndef ZOIB_CLI_USAGE_H
#define ZOIB_CLI_USAGE_H
#include "commands.h"

void describe(FILE *, const struct path &);
void command_index(FILE *);
void manual(FILE *);
#endif
