#ifndef ZOIB_CLI_PLATFORM_H
#define ZOIB_CLI_PLATFORM_H

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define MIDI_DEFAULT "winmm"
#define MIDI_FORMAT "winmm:INPUT_ID,OUTPUT_ID"
#define MIDI_DEVICE MIDI_FORMAT " (ZOIB_DEV)"
#define MIDI_BACKENDS MIDI_DEFAULT
#define MIDI_NOTES nullptr

typedef struct _stati64 local_stat;

int platform_init(void);

static inline int open_input(const char *path)
{
    return _open(path, _O_RDONLY | _O_BINARY | _O_NOINHERIT);
}

static inline int input_stat(int fd, local_stat *st)
{
    return _fstati64(fd, st);
}

static inline FILE *open_output(const char *path, int exclusive)
{
    /* MSVCRT's fopen does not reliably implement C11 exclusive creation. */
    int fd = _open(path, _O_WRONLY | _O_CREAT | _O_BINARY | _O_NOINHERIT |
                   (exclusive ? _O_EXCL : _O_TRUNC), _S_IREAD | _S_IWRITE);
    if (fd < 0) {
        return nullptr;
    }
    FILE *f = _fdopen(fd, "wb");
    if (!f) {
        int error = errno;
        _close(fd);
        errno = error;
    }
    return f;
}

static inline const char *local_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *back = strrchr(path, '\\');
    if (back && (!slash || back > slash)) {
        slash = back;
    }
    return slash ? slash + 1 : path;
}

#endif
