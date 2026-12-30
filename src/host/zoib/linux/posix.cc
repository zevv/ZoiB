/* POSIX raw MIDI, Unix socket and timed patch input. */
#include "stream.h"
#include "platform.h"
#include <dirent.h>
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

zoib_result monotonic_ms(void *ctx, uint64_t *out)
{
    (void)ctx;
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

zoib_result delay_ms(void *ctx, unsigned ms)
{
    (void)ctx;
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000 }, remaining;
    while (nanosleep(&t, &remaining) != 0) {
        if (errno != EINTR) {
            return ZOIB_EIO;
        }
        t = remaining;
    }
    return ZOIB_OK;
}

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
    const struct fd_midi *m = (const struct fd_midi *)ctx;
    uint64_t start;
    zoib_result rv = now_ms(&start);
    if (rv != ZOIB_OK) {
        return posix_error("MIDI write", rv);
    }
    while (size) {
        short events;
        rv = ready(m->fd, POLLOUT, start, 10000, &events);
        if (rv != ZOIB_OK) {
            if (rv == ZOIB_ETIMEDOUT) errno = ETIMEDOUT;
            return posix_error("MIDI write", rv);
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
    const struct fd_midi *m = (const struct fd_midi *)ctx;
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
    struct fd_midi *m = (struct fd_midi *)ctx;
    int fd = m->fd;
    free(m);
    return close(fd) == 0 ? ZOIB_OK : posix_error("MIDI close", ZOIB_EIO);
}

static zoib_result open_path(struct midi *m, const char *path)
{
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
    struct fd_midi *context = (struct fd_midi *)malloc(sizeof *context);
    if (!context) {
        perror(path);
        close(fd);
        return ZOIB_ENOMEM;
    }
    *context = { fd, is_socket };
    *m = { { .context = context, .send = fd_send, .receive = fd_receive }, fd_close };
    return ZOIB_OK;
}

static int raw_device(const struct dirent *entry)
{
    const char *name = entry->d_name;
    if (strncmp(name, "midiC", 5) || (entry->d_type != DT_CHR && entry->d_type != DT_UNKNOWN)) {
        return 0;
    }
    const char *card = name + 5;
    const char *end = card + strspn(card, "0123456789");
    if (end == card || *end != 'D') {
        return 0;
    }
    const char *device = end + 1;
    return *device && !device[strspn(device, "0123456789")];
}

/* List without opening any ports, or open exactly the first listed port.
 * Never send probes or silently switch targets when a device is busy. */
static zoib_result raw_devices(struct midi *m, int verbose)
{
    struct dirent **entries = nullptr;
    int count = scandir("/dev/snd", &entries, raw_device, versionsort);
    if (count < 0 && errno != ENOENT) {
        return posix_error("/dev/snd", ZOIB_EIO);
    }
    zoib_result rv = ZOIB_OK;
    if (count <= 0) {
        fputs("No raw MIDI devices in /dev/snd. Use --dev or ZOIB_DEV to select a device.\n", stderr);
        if (m) {
            rv = ZOIB_ENOENT;
        }
    } else if (m) {
        char path[sizeof "/dev/snd/" + NAME_MAX];
        snprintf(path, sizeof path, "/dev/snd/%s", entries[0]->d_name);
        if (verbose) {
            fprintf(stderr, "MIDI: %s (auto)\n", path);
        }
        rv = open_path(m, path);
    }
    for (int i = 0; i < count; ++i) {
        if (!m && rv == ZOIB_OK && printf("/dev/snd/%s\n", entries[i]->d_name) < 0) {
            rv = posix_error("stdout", ZOIB_EIO);
        }
        free(entries[i]);
    }
    free(entries);
    return rv;
}

static zoib_result raw_midi_list(void)
{
    return raw_devices(nullptr, 0);
}

const struct midi_backend midi_backends[] = {
    { MIDI_DEFAULT, raw_midi_list }, { "jack", jack_midi_list }, {0}
};

zoib_result midi_open(struct midi *m, const char *path, int verbose)
{
    if (!path || !*path) {
        return raw_devices(m, verbose);
    }
    if (!strncmp(path, "jack:", 5)) {
        return jack_midi_open(m, path + 5);
    }
    if (path[strcspn(path, ":/")] == ':' && strncmp(path, "unix:", 5)) {
        fprintf(stderr, "error: unknown MIDI backend in '%s'\n", path);
        return ZOIB_EINVAL;
    }
    return open_path(m, path);
}
