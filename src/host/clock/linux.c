#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <time.h>
#include "host_clock.h"

zoib_result now_ms(uint64_t *out)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        return ZOIB_EIO;
    }
    if (t.tv_nsec < 0 || t.tv_nsec >= 1000000000) {
        errno = EOVERFLOW;
        return ZOIB_EIO;
    }
    uint64_t fraction = t.tv_nsec / 1000000;
    if ((uintmax_t)t.tv_sec > (UINT64_MAX - fraction) / 1000) {
        errno = EOVERFLOW;
        return ZOIB_EIO;
    }
    *out = (uint64_t)t.tv_sec * 1000 + fraction;
    return ZOIB_OK;
}

zoib_result delay_ms(unsigned ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000 }, remaining;
    while (nanosleep(&t, &remaining) != 0) {
        if (errno != EINTR) {
            return ZOIB_EIO;
        }
        t = remaining;
    }
    return ZOIB_OK;
}
