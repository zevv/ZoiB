#ifndef ZOIB_CLI_GRAPH_H
#define ZOIB_CLI_GRAPH_H
#include "zoib.h"

#define TYPE_CODE_LIMIT (2u * ZOIB_CUSTOM_TYPE)

struct editor;
struct patch_verb { const char *name, *args, *text; };
void patch_help(void);
void patch_commands(int details);
const struct patch_verb *patch_verb(const char *name);
const char *patch_topic(const char *name);
zoib_result patch_guide(const struct editor *, int, char **, const char **problem);
zoib_result patch_session(zoib_patch *patch, zoib_session *session);
void print_label(const char *);
#endif
