#define _POSIX_C_SOURCE 200809L
#include "capture.h"

#include <errno.h>
#include <fcntl.h>
#include "jack_api.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2 && ATOMIC_INT_LOCK_FREE == 2,
               "capture requires lock-free JACK callback atomics");

#define CLIENT_NAME "zoib-patch"
#define HISTORY_SECONDS (ZOIB_CAPTURE_MAX_MS / 1000u)
#define ATTEMPTS 8
#define MAX_POSITION (0xffffffffffffULL) /* slots use the low 16 bits for PCM */

typedef unsigned long long word;

enum control {
    CONNECTED = 1, FREEWHEEL = 2, SHUTDOWN = 4, RATE_CHANGED = 8, OVERFLOW = 16,
    GENERATION = 32
};

struct history {
    word state, end;
    unsigned frames;
};

struct zoib_capture {
    jack_client_t *client;
    jack_port_t *in;
    char *client_name, *port_name;
    uint32_t rate;
    unsigned limit, capacity;
    atomic_ullong state;
    atomic_ullong *samples;

    /* One process writer publishes a coherent tuple with pub_seq. */
    atomic_ullong pub_seq, pub_state, pub_end;
    atomic_uint pub_frames;
    word seq;
    struct history writer;
    jack_nframes_t next_time, last_period;
};

static zoib_result fail(int error)
{
    errno = error;
    switch (error) {
    case EINVAL: return ZOIB_EINVAL;
    case ENOMEM: return ZOIB_ENOMEM;
    case EAGAIN:
    case EADDRINUSE: return ZOIB_EBUSY;
    case ENOENT: return ZOIB_ENOENT;
    case ESTALE: return ZOIB_ESTALE;
    case EEXIST: return ZOIB_EEXIST;
    case EOVERFLOW:
    case ENAMETOOLONG: return ZOIB_ELIMIT;
    default: return ZOIB_EIO;
    }
}

static int fault(word state)
{
    if (state & SHUTDOWN) return ECONNRESET;
    if (state & RATE_CHANGED) return ESTALE;
    if (state & OVERFLOW) return EOVERFLOW;
    return 0;
}

static bool capturing(word state)
{
    return (state & CONNECTED) && !(state & FREEWHEEL) && !fault(state);
}

static void shutdown_cb(void *ctx)
{
    struct zoib_capture *a = ctx;
    atomic_fetch_or(&a->state, SHUTDOWN);
}

static int rate_cb(jack_nframes_t rate, void *ctx)
{
    struct zoib_capture *a = ctx;
    if (rate != a->rate)
        atomic_fetch_or(&a->state, RATE_CHANGED);
    return 0;
}

static int xrun_cb(void *ctx)
{
    struct zoib_capture *a = ctx;
    atomic_fetch_add(&a->state, GENERATION);
    return 0;
}

static int period_cb(jack_nframes_t frames, void *ctx)
{
    (void)frames;
    return xrun_cb(ctx);
}

static void freewheel_cb(int on, void *ctx)
{
    struct zoib_capture *a = ctx;
    word old = atomic_load(&a->state), next;
    do {
        next = ((old & ~(word)FREEWHEEL) | (on ? FREEWHEEL : 0)) + GENERATION;
    } while (!atomic_compare_exchange_weak(&a->state, &old, next));
}

/* JACK delivers graph notifications outside the process callback. Do not
 * query the graph from process_cb (some JACK libraries lock their graph). */
static void refresh_route(struct zoib_capture *a, bool changed)
{
    for (unsigned i = 0; i < ATTEMPTS; ++i) {
        word old = atomic_load(&a->state);
        if (fault(old)) return;
        word route = jack.port_connected(a->in) > 0 ? CONNECTED : 0;
        if (!changed && (old & CONNECTED) == route) return;
        word next = ((old & ~(word)CONNECTED) | route) + GENERATION;
        if (atomic_compare_exchange_strong(&a->state, &old, next)) return;
    }
    /* Preserve invalidation under contention even if the foreground must
     * refresh the route again at its next status/save call. */
    atomic_fetch_add(&a->state, GENERATION);
}

static void graph_cb(jack_port_id_t left, jack_port_id_t right, int connect, void *ctx)
{
    struct zoib_capture *a = ctx;
    (void)connect;
    if (jack.port_by_id(a->client, left) == a->in ||
        jack.port_by_id(a->client, right) == a->in)
        refresh_route(a, true);
}

static uint16_t pcm16(float sample)
{
    if (sample != sample) return 0; /* NaN */
    if (sample >= 1.0f) return 32767;
    if (sample <= -1.0f) return 32768;
    return (uint16_t)(int)(sample * 32768.0f);
}

static void publish(struct zoib_capture *a)
{
    /* If a reader sees a newer field via acquire, it must also see the
     * preceding odd seq (or later). If it sees the completed even seq
     * first, all corresponding fields and slots are visible to it. */
    atomic_store_explicit(&a->pub_seq, ++a->seq, memory_order_release);
    atomic_store_explicit(&a->pub_state, a->writer.state, memory_order_release);
    atomic_store_explicit(&a->pub_end, a->writer.end, memory_order_release);
    atomic_store_explicit(&a->pub_frames, a->writer.frames, memory_order_release);
    atomic_store_explicit(&a->pub_seq, ++a->seq, memory_order_release);
}

static int process_cb(jack_nframes_t frames, void *ctx)
{
    struct zoib_capture *a = ctx;
    word state = atomic_load_explicit(&a->state, memory_order_acquire);
    if (!capturing(state)) return 0;
    const float *in = jack.port_get_buffer(a->in, frames);
    if (!in || !frames) return xrun_cb(a);
    jack_nframes_t time = jack.last_frame_time(a->client);
    if (state == a->writer.state && (time != a->next_time || frames != a->last_period)) {
        /* Also catch a frame-clock gap or period change before JACK's
         * asynchronous notification reaches us. */
        if (atomic_fetch_add(&a->state, GENERATION) != state) return 0;
        state += GENERATION;
    }
    if (state != a->writer.state) a->writer.frames = 0;
    a->writer.state = state;
    a->next_time = time + frames; /* JACK's 32-bit clock wraps */
    a->last_period = frames;
    if (a->writer.end > MAX_POSITION - frames) {
        atomic_fetch_or(&a->state, OVERFLOW);
        return 0;
    }

    /* A spare second of slots lets a foreground copy of a full 10 seconds
     * coexist with incoming audio. A per-slot position detects overwrite
     * even if the writer is preempted before publishing the new end. */
    unsigned skip = frames > a->capacity ? frames - a->capacity : 0;
    word pos = a->writer.end + skip;
    unsigned slot = pos % a->capacity;
    for (unsigned i = skip; i < frames; ++i) {
        word sample = (++pos << 16) | pcm16(in[i]);
        atomic_store_explicit(&a->samples[slot], sample, memory_order_relaxed);
        if (++slot == a->capacity) slot = 0;
    }
    a->writer.end = pos;
    a->writer.frames = frames > a->limit - a->writer.frames ?
                       a->limit : a->writer.frames + frames;
    publish(a);
    return 0;
}

static void free_capture(struct zoib_capture *a)
{
    free(a->samples);
    free(a->client_name);
    free(a->port_name);
    free(a);
}

zoib_result zoib_capture_stop(struct zoib_capture *a)
{
    if (!a) {
        return ZOIB_OK;
    }
    if (a->client && jack.client_close(a->client)) {
        /* JACK may still call us; retain all callback state. */
        return fail(EIO);
    }
    free_capture(a);
    return ZOIB_OK;
}

zoib_result zoib_capture_start(struct zoib_capture **out)
{
    if (!out) {
        return fail(EINVAL);
    }
    *out = NULL;
    if (!jack_load()) {
        return fail(ENOTSUP);
    }
    struct zoib_capture *a = calloc(1, sizeof *a);
    if (!a) {
        return fail(errno);
    }
    atomic_init(&a->state, 0);
    atomic_init(&a->pub_seq, 0);
    atomic_init(&a->pub_state, 0);
    atomic_init(&a->pub_end, 0);
    atomic_init(&a->pub_frames, 0);

    int error = EIO;
    jack_status_t status = 0;
    jack_client_t *c = a->client = jack.client_open(CLIENT_NAME, JackNoStartServer | JackUseExactName, &status);
    if (!c) {
        if (status & JackNameNotUnique) {
            error = EADDRINUSE;
        } else if (status & JackServerFailed) {
            error = ENODEV;
        }
        goto done;
    }
    jack.on_shutdown(c, shutdown_cb, a);
    const char *name = jack.get_client_name(c);
    if (!name) {
        goto done;
    }
    if (strcmp(name, CLIENT_NAME)) {
        error = EADDRINUSE;
        goto done;
    }
    a->in = jack.port_register(c, "in", JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
    if (!a->in) {
        goto done;
    }
    const char *port = jack.port_name(a->in);
    if (!port) {
        goto done;
    }
    a->client_name = strdup(name);
    a->port_name = strdup(port);
    if (!a->client_name || !a->port_name) {
        error = ENOMEM;
        goto done;
    }
    a->rate = jack.get_sample_rate(c);
    if (!a->rate) {
        goto done;
    }
    if (a->rate > (UINT32_MAX - 36) / (2 * HISTORY_SECONDS) ||
        (uint64_t)a->rate * (HISTORY_SECONDS + 1) > SIZE_MAX / sizeof *a->samples) {
        error = EOVERFLOW;
        goto done;
    }
    a->limit = a->rate * HISTORY_SECONDS;
    a->capacity = a->limit + a->rate;
    a->samples = malloc(a->capacity * sizeof *a->samples);
    if (!a->samples) {
        error = ENOMEM;
        goto done;
    }
    for (unsigned i = 0; i < a->capacity; ++i) {
        atomic_init(&a->samples[i], 0);
    }

    if (jack.set_sample_rate_callback(c, rate_cb, a) ||
        jack.set_buffer_size_callback(c, period_cb, a) ||
        jack.set_port_connect_callback(c, graph_cb, a) ||
        jack.set_freewheel_callback(c, freewheel_cb, a) ||
        jack.set_xrun_callback(c, xrun_cb, a) ||
        jack.set_process_callback(c, process_cb, a) || jack.activate(c)) {
        goto done;
    }
    refresh_route(a, false);
    if ((error = fault(atomic_load(&a->state)))) {
        goto done;
    }
    *out = a;
    return ZOIB_OK;

done:
    (void)zoib_capture_stop(a);
    return fail(error);
}

static bool view(const struct zoib_capture *a, struct history *h)
{
    for (unsigned i = 0; i < ATTEMPTS; ++i) {
        word state = atomic_load(&a->state);
        if (!capturing(state)) {
            *h = (struct history){ .state = state };
            return true;
        }
        word seq = atomic_load_explicit(&a->pub_seq, memory_order_acquire);
        if (seq & 1) {
            continue;
        }
        word stored = atomic_load_explicit(&a->pub_state, memory_order_acquire);
        word end = atomic_load_explicit(&a->pub_end, memory_order_acquire);
        unsigned frames = atomic_load_explicit(&a->pub_frames, memory_order_acquire);
        if (atomic_load_explicit(&a->pub_seq, memory_order_relaxed) != seq ||
            atomic_load(&a->state) != state) {
            continue;
        }
        *h = (struct history){ state, end, stored == state ? frames : 0 };
        return true;
    }
    return false;
}

zoib_result zoib_capture_get_status(struct zoib_capture *a, struct zoib_capture_status *out)
{
    if (!a || !out) {
        return fail(EINVAL);
    }
    refresh_route(a, false);
    struct history h;
    if (!view(a, &h)) {
        return fail(EAGAIN);
    }
    *out = (struct zoib_capture_status){
        .client_name = a->client_name, .port_name = a->port_name,
        .sample_rate = a->rate, .available_frames = h.frames,
        .connected = (h.state & CONNECTED) && !(h.state & SHUTDOWN),
        .ready = h.frames != 0, .generation = h.state / GENERATION, .fault = fault(h.state)
    };
    return ZOIB_OK;
}

static void put16(unsigned char *p, uint16_t value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void put32(unsigned char *p, uint32_t value)
{
    put16(p, (uint16_t)value);
    put16(p + 2, (uint16_t)(value >> 16));
}

static bool copy_samples(const struct zoib_capture *a, const struct history *h,
                         unsigned frames, unsigned char *pcm)
{
    word pos = h->end - frames;
    unsigned slot = pos % a->capacity;
    for (unsigned i = 0; i < frames; ++i) {
        word sample = atomic_load_explicit(&a->samples[slot], memory_order_relaxed);
        if ((sample >> 16) != ++pos) return false;
        put16(pcm + 2 * i, (uint16_t)sample);
        if (++slot == a->capacity) slot = 0;
    }
    return atomic_load(&a->state) == h->state;
}

/* The WAV helpers return errno details by value, including across cleanup. */
static int write_all(int fd, const unsigned char *bytes, size_t count)
{
    while (count) {
        size_t chunk = count > 65536 ? 65536 : count;
        ssize_t n = write(fd, bytes, chunk);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            return errno;
        }
        if (!n) {
            return EIO;
        }
        bytes += n;
        count -= (size_t)n;
    }
    return 0;
}

static int save_wav(const char *path, uint32_t rate, uint32_t frames, const unsigned char *pcm)
{
    uint32_t bytes = frames * 2;
    unsigned char header[44] = {0};
    memcpy(header, "RIFF", 4);
    put32(header + 4, 36 + bytes);
    memcpy(header + 8, "WAVEfmt ", 8);
    put32(header + 16, 16);
    put16(header + 20, 1); /* PCM */
    put16(header + 22, 1); /* mono */
    put32(header + 24, rate);
    put32(header + 28, rate * 2);
    put16(header + 32, 2);
    put16(header + 34, 16);
    memcpy(header + 36, "data", 4);
    put32(header + 40, bytes);

    /* Finish the WAV in the destination directory before publishing it.
     * link fails with EEXIST instead of replacing any destination. */
    const char *slash = strrchr(path, '/');
    if (slash && !slash[1]) {
        return EINVAL;
    }
    size_t dir = slash ? (size_t)(slash - path) + 1 : 0;
    static const char suffix[] = ".zoib-capture-XXXXXX";
    if (dir > SIZE_MAX - sizeof suffix) {
        return ENAMETOOLONG;
    }
    char *temp = malloc(dir + sizeof suffix);
    if (!temp) {
        return errno;
    }
    memcpy(temp, path, dir);
    memcpy(temp + dir, suffix, sizeof suffix);
    int fd = mkstemp(temp);
    int error;
    if (fd < 0) {
        error = errno;
    } else {
        error = write_all(fd, header, sizeof header);
        if (!error) {
            error = write_all(fd, pcm, bytes);
        }
        if (!error && fsync(fd)) {
            error = errno;
        }
        if (close(fd) && !error) {
            error = errno;
        }
        if (!error && link(temp, path)) {
            error = errno;
        }
        if (unlink(temp) && !error) {
            error = errno;
        }
    }
    free(temp);
    return error;
}

zoib_result zoib_capture_save(struct zoib_capture *a, unsigned ms, const char *path)
{
    if (!a || !path || !*path || !ms || ms > ZOIB_CAPTURE_MAX_MS) {
        return fail(EINVAL);
    }
    unsigned frames = (uint64_t)a->rate * ms / 1000;
    if (!frames) {
        return fail(EINVAL);
    }
    unsigned char *pcm = NULL;
    int error = EAGAIN;
    for (unsigned i = 0; i < ATTEMPTS; ++i) {
        refresh_route(a, false);
        struct history h;
        if (!view(a, &h)) {
            continue;
        }
        if ((error = fault(h.state))) {
            break;
        }
        if (!(h.state & CONNECTED)) {
            error = ENOTCONN;
            break;
        }
        if (h.frames < frames) {
            error = ENODATA;
            break;
        }
        if (!pcm && !(pcm = malloc(frames * 2u))) {
            error = ENOMEM;
            break;
        }
        error = EAGAIN;
        if (copy_samples(a, &h, frames, pcm)) {
            refresh_route(a, false);
            if (atomic_load(&a->state) != h.state) {
                continue;
            }
            error = save_wav(path, a->rate, frames, pcm);
            break;
        }
    }
    free(pcm);
    return error ? fail(error) : ZOIB_OK;
}
