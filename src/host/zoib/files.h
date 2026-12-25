#ifndef ZOIB_CLI_FILES_H
#define ZOIB_CLI_FILES_H
#include "zoib.h"

zoib_result load(const char *path, size_t limit, struct zoib_blob *blob);
zoib_result save(const char *path, const uint8_t *bytes, size_t size, int exclusive);
#endif
