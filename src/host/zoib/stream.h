#ifndef ZOIB_CLI_STREAM_H
#define ZOIB_CLI_STREAM_H
#include "zoib.h"

/* Private CLI interface. The backend owns its context through close()
 * and reports platform-specific errors where they occur. */
struct midi {
    struct zoib_io io;
    zoib_result (*close)(void *);
};

struct midi_backend {
    const char *name;
    zoib_result (*list)(void);
    zoib_result (*open)(struct midi *, const char *address);
};

extern const struct midi_backend default_midi;
zoib_result midi_open(struct midi *, const char *path);
zoib_result midi_open_backend(struct midi *, const char *path, size_t scheme);

struct stream {
    struct midi midi;
    int verbose;
};
zoib_result stream_open(struct stream *, const char *path, struct zoib_io *);
zoib_result stream_close(struct stream *);
zoib_result midi_list(const char *backend);
#endif
