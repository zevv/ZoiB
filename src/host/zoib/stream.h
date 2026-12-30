#ifndef ZOIB_CLI_STREAM_H
#define ZOIB_CLI_STREAM_H
#include "zoib.h"

/* Private CLI interface. The backend owns its context through close()
 * and reports its own failures, except for invalid callback arguments
 * and receive timeouts (the SDK owns the retry policy). */
struct midi {
    struct zoib_io io;
    zoib_result (*close)(void *);
};

zoib_result monotonic_ms(void *, uint64_t *out);
zoib_result delay_ms(void *, unsigned ms);
static inline zoib_result now_ms(uint64_t *out) { return monotonic_ms(nullptr, out); }

struct midi_backend {
    const char *name;
    zoib_result (*list)(void);
};
extern const struct midi_backend midi_backends[];
#ifdef ZOIB_JACK
zoib_result jack_midi_list(void);
zoib_result jack_midi_open(struct midi *, const char *address);
#endif
zoib_result midi_open(struct midi *, const char *path, int verbose);

struct stream {
    struct midi midi;
    int verbose;
    zoib_result reported; /* Last transport failure already diagnosed by the backend. */
};
zoib_result stream_open(struct stream *, const char *path, struct zoib_io *);
zoib_result stream_close(struct stream *);
#endif
