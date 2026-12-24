/* POSIX raw MIDI, Unix socket and timed patch input. */
#define _POSIX_C_SOURCE 200809L
#include "stream.h"
#include "host_clock.h"
#include "input.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

struct fd_midi {
    int fd;
    bool is_socket;
};

static zoib_result posix_error(const char *operation, zoib_result rv)
{
    perror(operation);
    return rv;
}

static zoib_result ready(int fd, short events, uint64_t start, unsigned timeout,
                         short *revents)
{
    struct pollfd p = { .fd = fd, .events = events };
    for (;;) {
        uint64_t now;
        zoib_result rv = now_ms(&now);
        if (rv != ZOIB_OK) {
            return rv;
        }
        uint64_t elapsed = now - start;
        if (elapsed >= timeout) {
            return ZOIB_ETIMEDOUT;
        }
        unsigned left = timeout - (unsigned)elapsed;
        /* A capped poll or an interrupt does not reset the deadline. */
        int rc = poll(&p, 1, left > INT_MAX ? INT_MAX : (int)left);
        if (rc > 0) {
            if (p.revents & POLLNVAL) {
                errno = EBADF;
                return ZOIB_EIO;
            }
            *revents = p.revents;
            return ZOIB_OK;
        }
        if (rc < 0 && errno != EINTR) {
            return ZOIB_EIO;
        }
        if (rc == 0 && left <= INT_MAX) {
            return ZOIB_ETIMEDOUT;
        }
    }
}

zoib_result input_read(char *buf, unsigned timeout, unsigned *out)
{
    if (!buf || !out) {
        return ZOIB_EINVAL;
    }
    uint64_t start;
    zoib_result rv = now_ms(&start);
    if (rv != ZOIB_OK) {
        return rv;
    }
    for (;;) {
        short events;
        rv = ready(STDIN_FILENO, POLLIN, start, timeout, &events);
        if (rv != ZOIB_OK) {
            return rv;
        }
        ssize_t n = read(STDIN_FILENO, buf, INPUT_SIZE);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ZOIB_EIO;
        }
        *out = (unsigned)n;
        return ZOIB_OK;
    }
}

static bool retry_io(short events)
{
    if (errno == EINTR) {
        return true;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
        if (!(events & (POLLERR | POLLHUP))) {
            return true;
        }
        /* Any queued input has already had a chance to drain. */
        errno = (events & POLLHUP) ? EPIPE : EIO;
    }
    return false;
}

static zoib_result fd_send(void *ctx, const uint8_t *p, size_t size)
{
    const struct fd_midi *m = ctx;
    uint64_t start;
    zoib_result rv = now_ms(&start);
    if (rv != ZOIB_OK) {
        return posix_error("MIDI write", rv);
    }
    while (size) {
        short events;
        rv = ready(m->fd, POLLOUT, start, 10000, &events);
        if (rv != ZOIB_OK) {
            return rv == ZOIB_ETIMEDOUT ? rv : posix_error("MIDI write", rv);
        }
        ssize_t n = m->is_socket ? send(m->fd, p, size, MSG_NOSIGNAL) : write(m->fd, p, size);
        if (n < 0 && retry_io(events)) {
            continue;
        }
        if (n == 0) {
            errno = EIO;
        }
        if (n <= 0) {
            return posix_error("MIDI write", ZOIB_EIO);
        }
        p += n;
        size -= (size_t)n;
    }
    return ZOIB_OK;
}

static zoib_result fd_receive(void *ctx, uint8_t *p, size_t size, unsigned timeout,
                              size_t *received)
{
    const struct fd_midi *m = ctx;
    if (!size) {
        return ZOIB_EINVAL;
    }
    uint64_t start;
    zoib_result rv = now_ms(&start);
    if (rv != ZOIB_OK) {
        return posix_error("MIDI read", rv);
    }
    for (;;) {
        short events;
        rv = ready(m->fd, POLLIN, start, timeout, &events);
        if (rv != ZOIB_OK) {
            return rv == ZOIB_ETIMEDOUT ? rv : posix_error("MIDI read", rv);
        }
        ssize_t n = read(m->fd, p, size);
        if (n < 0 && retry_io(events)) {
            continue;
        }
        if (n == 0) {
            errno = EPIPE;
        }
        if (n <= 0) {
            return posix_error("MIDI read", ZOIB_EIO);
        }
        *received = (size_t)n;
        return ZOIB_OK;
    }
}

static zoib_result fd_close(void *ctx)
{
    struct fd_midi *m = ctx;
    int fd = m->fd;
    free(m);
    return close(fd) == 0 ? ZOIB_OK : posix_error("MIDI close", ZOIB_EIO);
}

zoib_result midi_open(struct midi *m, const char *path)
{
    size_t scheme = strcspn(path, ":/");
    if (path[scheme] == ':' && strncmp(path, "unix:", 5)) {
        return midi_open_backend(m, path, scheme);
    }
    bool is_socket = !strncmp(path, "unix:", 5);
    int fd;
    if (is_socket) {
        struct sockaddr_un addr = { .sun_family = AF_UNIX };
        if (strlen(path + 5) >= sizeof addr.sun_path) {
            errno = ENAMETOOLONG;
            return posix_error(path, ZOIB_EIO);
        }
        strcpy(addr.sun_path, path + 5);
        fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof addr)) {
            perror(path);
            close(fd);
            return ZOIB_EIO;
        }
    } else {
        fd = open(path, O_RDWR | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    }
    if (fd < 0) {
        return posix_error(path, ZOIB_EIO);
    }
    struct fd_midi *context = malloc(sizeof *context);
    if (!context) {
        perror(path);
        close(fd);
        return ZOIB_ENOMEM;
    }
    *context = (struct fd_midi){ fd, is_socket };
    *m = (struct midi){ { context, fd_send, fd_receive }, fd_close };
    return ZOIB_OK;
}
