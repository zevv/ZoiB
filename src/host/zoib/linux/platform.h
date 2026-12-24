#ifndef ZOIB_CLI_PLATFORM_H
#define ZOIB_CLI_PLATFORM_H

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MIDI_DEFAULT "raw"
#define MIDI_EXAMPLE "'jack:SOURCE|DESTINATION'"
#define MIDI_FORMAT "Raw MIDI path, unix:PATH or " MIDI_EXAMPLE

typedef struct stat local_stat;

static inline void platform_init(void)
{
    signal(SIGPIPE, SIG_IGN);
}

static inline int open_input(const char *path)
{
    return open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
}

static inline int input_stat(int fd, local_stat *st)
{
    return fstat(fd, st);
}

static inline FILE *open_output(const char *path, int exclusive)
{
    return fopen(path, exclusive ? "wbx" : "wb");
}

static inline const char *local_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

int live(int argc, char **argv);

#endif
