#define _POSIX_C_SOURCE 200809L
#include "files.h"
#include "result.h"
#include "platform.h"
#include <errno.h>
#include <stdlib.h>

/* Local file errors already include the path. Read at most one extra byte
 * to detect growth since stat, before passing any data to the SDK. */
static zoib_result read_file(int fd, const char *path, size_t limit, input_file *file)
{
    local_stat st;
    if (input_stat(fd, &st)) {
        perror(path);
        return ZOIB_EIO;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > limit) {
        fprintf(stderr, "%s: expected regular file of at most %zu bytes\n", path, limit);
        return ZOIB_EINVAL;
    }
    size_t size = (size_t)st.st_size;
    auto bytes = zoib::allocate<uint8_t>(size + 1);
    if (!bytes) {
        diagnose(path, ZOIB_ENOMEM);
        return ZOIB_ENOMEM;
    }
    size_t got = 0;
    while (got <= size) {
        ssize_t n = read(fd, bytes.get() + got, size + 1 - got);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            perror(path);
            return ZOIB_EIO;
        }
        if (!n) break;
        got += (size_t)n;
    }
    if (got != size) {
        fprintf(stderr, "%s: size changed during read\n", path);
        return ZOIB_EIO;
    }
    *file = {std::move(bytes), size};
    return ZOIB_OK;
}

zoib_result load(const char *path, size_t limit, input_file *file)
{
    int fd = open_input(path);
    if (fd < 0) {
        perror(path);
        return ZOIB_EIO;
    }
    input_file pending;
    zoib_result rc = read_file(fd, path, limit, &pending);
    if (close(fd) && rc == ZOIB_OK) {
        perror(path);
        return ZOIB_EIO;
    }
    if (rc == ZOIB_OK) *file = std::move(pending);
    return rc;
}

zoib_result save(const char *path, const uint8_t *bytes, size_t size, int exclusive)
{
    FILE *f = open_output(path, exclusive);
    if (!f) {
        perror(path);
        return ZOIB_EIO;
    }
    size_t n = fwrite(bytes, 1, size, f);
    if (fclose(f) || n != size) {
        fprintf(stderr, "%s: write failed\n", path);
        return ZOIB_EIO;
    }
    return ZOIB_OK;
}
