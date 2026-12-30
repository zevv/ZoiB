#ifndef ZOIB_LIVE_AUDIO_H
#define ZOIB_LIVE_AUDIO_H
#include "bridge.h"
#include "zoib_result.h"

/* The runner owns the bridge. The backend supplies one float buffer per
 * present jack for each live_process() call. */
struct runner {
    struct live_bridge bridge;
    std::atomic_int disconnected;
    void *audio; /* Initially nullptr; owned backend state. */
};

struct audio_backend {
    const char *name, *label;
    /* Open publishes audio once it acquires a client, even if setup fails.
     * After open, the runner calls close exactly once if audio is nonnull.
     * Successful close quiesces callbacks before freeing and clearing audio.
     * If close fails, audio, runner and bridge stay valid until process exit. */
    zoib_result (*open)(struct runner *, const char *name);
    zoib_result (*close)(struct runner *);
};
extern const struct audio_backend jack_audio;
#endif
