#ifndef ZOIB_CLI_ASSET_H
#define ZOIB_CLI_ASSET_H
#include "commands.h"
#include "zoib.h"

/* Operand parser: a name that the pedal can list and read (zname.h)
 * with the extension of the kind. example names a valid file in the
 * error message. */
int asset_filename(enum zoib_asset, const char *example, struct invocation *, int index);
/* Compile argv[0] into argv[1] and print the summary. */
int asset_compile(enum zoib_asset, const struct invocation *);
#endif
