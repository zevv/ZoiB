#ifndef ZOIB_CLI_CAPTURE_H
#define ZOIB_CLI_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>
#include "zoib_result.h"

#define ZOIB_CAPTURE_MAX_MS 10000u

struct zoib_capture;

struct zoib_capture_status {
    const char *client_name;  /* borrowed until stop, even after JACK shutdown */
    const char *port_name;    /* full JACK port name, same lifetime */
    uint32_t sample_rate;
    uint32_t available_frames; /* continuous history, up to 10 seconds */
    bool connected;           /* at least one route into our input */
    bool ready;               /* any continuous history; check requested length */
    uint64_t generation;      /* increases on capture discontinuities */
    int fault;                /* terminal errno value, or 0; restart to recover */
};

/* Foreground only, one owner. On failure errno gives POSIX detail; never print.
 * Start requests zoib-patch:in, does not start JACK or connect any ports.
 * A failed start leaves *out nullptr. Stop consumes the handle even on failure
 * (nullptr is fine); if JACK close fails, callback storage is retained. */
zoib_result zoib_capture_start(struct zoib_capture **out);
zoib_result zoib_capture_stop(struct zoib_capture *capture);
zoib_result zoib_capture_get_status(struct zoib_capture *capture, struct zoib_capture_status *out);

/* Save the latest complete duration, rounded down to whole frames, as
 * mono PCM16 WAV. Never overwrite path. In errno, ENOTCONN means no input
 * route, ENODATA means insufficient continuous history, and EAGAIN means retry. */
zoib_result zoib_capture_save(struct zoib_capture *capture, unsigned duration_ms, const char *path);

#endif
