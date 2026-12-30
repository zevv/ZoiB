/* JACK MIDI adapter. Only the foreground waits; the process callback owns
 * JACK buffers for one cycle. One synchronous writer needs just one slot. */
#define _POSIX_C_SOURCE 200809L
#include "stream.h"
#include "platform.h"
#include <errno.h>
#include "jack_api.h"
#include <atomic>
#include <new>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static_assert(ATOMIC_INT_LOCK_FREE == 2, "JACK requires lock-free int atomics");

enum class TxState { Idle, Queued, Written };
static_assert(std::atomic<TxState>::is_always_lock_free);
struct jack_midi {
    jack_client_t *client;
    jack_port_t *in, *out;
    char *source, *destination;
    jack_ringbuffer_t *rx;
    std::atomic_int fault;
    std::atomic<TxState> state{TxState::Idle};
    size_t size;
    uint8_t message[256]; /* one complete panel CC or protocol SysEx */
};

static bool set_fault(struct jack_midi *m, int error)
{
    int clear = 0;
    return m->fault.compare_exchange_strong(clear, error);
}

static void shutdown_cb(void *ctx)
{
    set_fault((struct jack_midi *)ctx, ECONNRESET);
}

static int process(jack_nframes_t frames, void *ctx)
{
    struct jack_midi *m = (struct jack_midi *)ctx;
    void *in = jack.port_get_buffer(m->in, frames);
    void *out = jack.port_get_buffer(m->out, frames);
    jack.midi_clear_buffer(out);
    if (m->fault.load()) {
        return 0;
    }

    /* A subsequent cycle lets downstream clients consume the last CC
     * before a short-lived command disconnects its ports. */
    switch (m->state.load()) {
    case TxState::Idle:
        break;
    case TxState::Written:
        m->state.store(TxState::Idle);
        break;
    case TxState::Queued:
        if (jack.midi_event_write(out, 0, m->message, m->size)) {
            set_fault(m, EMSGSIZE);
            return 0;
        }
        m->state.store(TxState::Written);
        break;
    }

    /* JACK can split a SysEx across events or cycles. The session owns
     * framing, including interleaved realtime bytes. Never truncate. */
    uint32_t count = jack.midi_get_event_count(in);
    if (jack.midi_get_lost_event_count(in)) {
        set_fault(m, ENOBUFS);
        return 0;
    }
    for (uint32_t i = 0; i < count; ++i) {
        jack_midi_event_t event;
        if (jack.midi_event_get(&event, in, i)) {
            set_fault(m, EIO);
            break;
        }
        if (jack.ringbuffer_write_space(m->rx) < event.size ||
            jack.ringbuffer_write(m->rx, (const char *)event.buffer, event.size) != event.size) {
            set_fault(m, ENOBUFS);
            break;
        }
    }
    return 0;
}

static zoib_result jack_now(uint64_t *now)
{
    zoib_result rv = now_ms(now);
    if (rv != ZOIB_OK) perror("JACK MIDI wait");
    return rv;
}

static zoib_result wait_step(uint64_t start, unsigned timeout, long interval_ns)
{
    uint64_t now;
    zoib_result rv = jack_now(&now);
    if (rv != ZOIB_OK) {
        return rv;
    }
    if (now - start >= timeout) {
        return ZOIB_ETIMEDOUT;
    }
    const timespec delay{ .tv_nsec = interval_ns };
    if (nanosleep(&delay, nullptr) != 0 && errno != EINTR) {
        perror("JACK MIDI wait");
        return ZOIB_EIO;
    }
    return ZOIB_OK;
}

static zoib_result failed(struct jack_midi *m)
{
    int error = m->fault.load();
    if (error) {
        fprintf(stderr, "JACK MIDI: %s\n", strerror(error));
        return ZOIB_EIO;
    }
    return ZOIB_OK;
}

static int connected(struct jack_midi *m)
{
    return jack.port_connected_to(m->in, m->source) &&
           jack.port_connected_to(m->out, m->destination);
}

static zoib_result ready(struct jack_midi *m)
{
    zoib_result rv = failed(m);
    if (rv != ZOIB_OK) {
        return rv;
    }
    if (!connected(m)) {
        fputs("JACK MIDI ports are disconnected\n", stderr);
        return ZOIB_EIO;
    }
    return ZOIB_OK;
}

static zoib_result send_event(void *ctx, const uint8_t *p, size_t size)
{
    struct jack_midi *m = (struct jack_midi *)ctx;
    if (!p || !size) {
        return ZOIB_EINVAL;
    }
    if (size > sizeof m->message) {
        fputs("JACK MIDI message exceeds the send buffer\n", stderr);
        return ZOIB_ELIMIT;
    }
    zoib_result rv = ready(m);
    if (rv != ZOIB_OK) {
        return rv;
    }
    uint64_t start;
    rv = jack_now(&start);
    if (rv != ZOIB_OK) {
        return rv;
    }
    memcpy(m->message, p, size);
    m->size = size;
    m->state.store(TxState::Queued);
    while (m->state.load() != TxState::Idle) {
        rv = failed(m);
        if (rv != ZOIB_OK) {
            return rv;
        }
        rv = wait_step(start, 2000, 500000);
        if (rv == ZOIB_ETIMEDOUT) {
            rv = ready(m);
            /* Do not reuse the slot after an ambiguous send failure. */
            if (rv != ZOIB_OK) {
                set_fault(m, EIO);
                return rv;
            }
            if (!set_fault(m, ETIMEDOUT)) {
                return failed(m);
            }
            fputs("JACK MIDI send timed out\n", stderr);
            return ZOIB_ETIMEDOUT;
        }
        if (rv != ZOIB_OK) {
            set_fault(m, EIO);
            return rv;
        }
    }
    return ready(m);
}

static zoib_result receive(void *ctx, uint8_t *p, size_t size, unsigned timeout,
                           size_t *received)
{
    struct jack_midi *m = (struct jack_midi *)ctx;
    if (!p || !size || !received) {
        return ZOIB_EINVAL;
    }
    zoib_result rv = ready(m);
    if (rv != ZOIB_OK) {
        return rv;
    }
    uint64_t start;
    rv = jack_now(&start);
    if (rv != ZOIB_OK) {
        return rv;
    }
    for (;;) {
        rv = failed(m);
        if (rv != ZOIB_OK) {
            return rv;
        }
        size_t n = jack.ringbuffer_read(m->rx, (char *)p, size);
        if (n) {
            *received = n;
            return ZOIB_OK;
        }
        rv = wait_step(start, timeout, 500000);
        if (rv == ZOIB_ETIMEDOUT) {
            rv = ready(m);
            return rv == ZOIB_OK ? ZOIB_ETIMEDOUT : rv;
        }
        if (rv != ZOIB_OK) {
            return rv;
        }
    }
}

static zoib_result close_client(jack_client_t *c)
{
    int error = jack.client_close(c);
    if (error) {
        fprintf(stderr, "could not close JACK client (%d)\n", error);
        return ZOIB_EIO;
    }
    return ZOIB_OK;
}

static zoib_result close_midi(void *ctx)
{
    struct jack_midi *m = (struct jack_midi *)ctx;
    zoib_result rv = m->client ? close_client(m->client) : ZOIB_OK;
    if (rv != ZOIB_OK) {
        /* JACK may still call us; retain all callback state. */
        return rv;
    }
    if (m->rx) {
        jack.ringbuffer_free(m->rx);
    }
    free(m->source);
    free(m);
    return ZOIB_OK;
}

static zoib_result open_client(jack_client_t **out)
{
    jack_status_t status{};
    jack_client_t *c = jack.client_open("zoib", JackNoStartServer, &status);
    if (!c) {
        fprintf(stderr, "error: cannot open JACK client (status %#x)\n", (unsigned)status);
        return ZOIB_EIO;
    }
    *out = c;
    return ZOIB_OK;
}

zoib_result jack_midi_list(void)
{
    if (!jack_load()) {
        return ZOIB_ENOTSUP;
    }
    jack_client_t *c;
    zoib_result rv = open_client(&c);
    if (rv != ZOIB_OK) {
        return rv;
    }
    const char **ports = jack.get_ports(c, nullptr, JACK_DEFAULT_MIDI_TYPE, 0);
    if (ports) {
        for (size_t i = 0; ports[i]; ++i) {
            jack_port_t *p = jack.port_by_name(c, ports[i]);
            if (p) {
                const char *role = jack.port_flags(p) & JackPortIsOutput ? "source" : "destination";
                if (printf("%s\t%s\n", role, ports[i]) < 0) {
                    rv = ZOIB_EIO;
                    break;
                }
            }
        }
        jack.free(ports);
    }
    if (rv == ZOIB_OK && fflush(stdout) == EOF) {
        rv = ZOIB_EIO;
    }
    if (rv != ZOIB_OK) {
        fputs("could not write JACK MIDI port list\n", stderr);
    }
    zoib_result cleanup = close_client(c);
    return rv == ZOIB_OK ? cleanup : rv;
}

zoib_result jack_midi_open(struct midi *stream, const char *address)
{
    const char *split = strchr(address, '|');
    if (!split || split == address || !split[1] || strchr(split + 1, '|')) {
        fputs("error: expected --dev " MIDI_EXAMPLE "\n", stderr);
        return ZOIB_EINVAL;
    }
    if (!jack_load()) {
        return ZOIB_ENOTSUP;
    }
    struct jack_midi *m = (struct jack_midi *)malloc(sizeof *m);
    if (!m) {
        fputs("could not allocate JACK MIDI client state\n", stderr);
        return ZOIB_ENOMEM;
    }
    new (m) jack_midi{};
    jack_client_t *c;
    int error;
    m->source = strdup(address);
    m->rx = jack.ringbuffer_create(16384);
    zoib_result rv = ZOIB_ENOMEM;
    if (!m->source || !m->rx) {
        fputs("could not allocate JACK MIDI buffers\n", stderr);
        goto fail;
    }
    m->destination = m->source + (split - address);
    *m->destination = 0;
    ++m->destination;
    rv = open_client(&m->client);
    if (rv != ZOIB_OK) {
        goto fail;
    }
    c = m->client;
    jack.on_shutdown(c, shutdown_cb, m);
    m->in = jack.port_register(c, "in", JACK_DEFAULT_MIDI_TYPE, JackPortIsInput, 0);
    m->out = jack.port_register(c, "out", JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0);
    if (!m->in || !m->out) {
        fputs("could not register JACK MIDI ports\n", stderr);
        rv = ZOIB_EIO;
        goto fail;
    }
    error = jack.set_process_callback(c, process, m);
    if (!error) {
        error = jack.activate(c);
    }
    if (error) {
        fprintf(stderr, "could not activate JACK MIDI ports (%d)\n", error);
        rv = ZOIB_EIO;
        goto fail;
    }
    error = jack.connect(c, m->source, jack.port_name(m->in));
    if (!error) {
        error = jack.connect(c, jack.port_name(m->out), m->destination);
    }
    if (error) {
        fprintf(stderr, "cannot connect JACK MIDI ports (%d): %s\n", error, address);
        rv = ZOIB_EIO;
        goto fail;
    }
    /* Graph notifications can trail jack_connect, particularly on PipeWire. */
    uint64_t start;
    rv = jack_now(&start);
    while (rv == ZOIB_OK) {
        rv = failed(m);
        if (rv == ZOIB_OK && connected(m)) {
            *stream = { { .context = m, .send = send_event, .receive = receive }, close_midi };
            return ZOIB_OK;
        }
        if (rv == ZOIB_OK) {
            rv = wait_step(start, 2000, 1000000);
        }
    }
    if (rv == ZOIB_ETIMEDOUT) {
        fprintf(stderr, "JACK MIDI ports did not connect: %s\n", address);
    }
fail:
    (void)close_midi(m);
    return rv;
}
