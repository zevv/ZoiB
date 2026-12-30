#ifndef ZOIB_CLI_INPUT_H
#define ZOIB_CLI_INPUT_H
#include "zoib_result.h"

/* One patch session per CLI process. Read at most INPUT_SIZE bytes from stdin.
 * Set *out only on success (zero on EOF). ZOIB_ETIMEDOUT means refresh;
 * ZOIB_EIO is terminal and ZOIB_EINVAL indicates a null argument. */
constexpr int INPUT_SIZE = 1024;
zoib_result input_read(char *buf, unsigned timeout_ms, unsigned *out);

#endif
