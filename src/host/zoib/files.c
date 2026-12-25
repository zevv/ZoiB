#define _POSIX_C_SOURCE 200809L
#include "files.h"
#include "result.h"
#include "platform.h"
#include <errno.h>
#include <stdlib.h>

/* Local file errors already include the path. Read at most one extra byte
 * to detect growth since stat, before passing any data to the SDK. */
zoib_result load(const char *path, size_t limit, struct zoib_blob *blob)
{
    int fd = open_input(path);
    local_stat st;
    if (fd < 0) {
        perror(path);
        return ZOIB_EIO;
    }
    if (input_stat(fd, &st)) {
        perror(path);
        close(fd);
        return ZOIB_EIO;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > limit) {
        fprintf(stderr, "%s: expected regular file of at most %zu bytes\n", path, limit);
        close(fd);
        return ZOIB_EINVAL;
    }
    size_t size = (size_t)st.st_size;
    uint8_t *bytes = malloc(size + 1);
    if (!bytes) {
        diagnose(path, ZOIB_ENOMEM);
        close(fd);
        return ZOIB_ENOMEM;
    }
    size_t got = 0;
    zoib_result rc = ZOIB_OK;
    while (got <= size) {
        ssize_t n = read(fd, bytes + got, size + 1 - got);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            perror(path);
            rc = ZOIB_EIO;
            break;
        }
        if (!n) break;
        got += (size_t)n;
    }
    if (rc == ZOIB_OK && got != size) {
        fprintf(stderr, "%s: size changed during read\n", path);
        rc = ZOIB_EIO;
    }
    if (close(fd) && rc == ZOIB_OK) {
        perror(path);
        rc = ZOIB_EIO;
    }
    if (rc != ZOIB_OK) {
        free(bytes);
        return rc;
    }
    *blob = (struct zoib_blob){ bytes, size };
    return ZOIB_OK;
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
