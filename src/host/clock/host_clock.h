/* Private monotonic time for the SDK and CLI. Never exported by libzoib. */
#ifndef ZOIB_HOST_CLOCK_H
#define ZOIB_HOST_CLOCK_H

#include <stdint.h>
#include "zoib_result.h"

zoib_result now_ms(uint64_t *out);
zoib_result delay_ms(unsigned ms);

#endif
