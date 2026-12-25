#ifndef ZOIB_CLI_RESULT_H
#define ZOIB_CLI_RESULT_H
#include "zoib.h"

int exit_code(zoib_result);
void diagnose(const char *where, zoib_result);
zoib_result flush_output(void);
#endif
