/* Trace the synchronous boundary, never a MIDI callback. */
#include "stream.h"
#include <stdio.h>
#include <string.h>

static void trace(char direction, const uint8_t *p, size_t size)
{
    fputc(direction, stderr);
    for (size_t i = 0; i < size; ++i) {
        fprintf(stderr, " %02x", (unsigned)p[i]);
    }
    fputc('\n', stderr);
}

static zoib_result transmit(void *ctx, const uint8_t *p, size_t size)
{
    struct stream *s = ctx;
    const struct zoib_io *io = &s->midi.io;
    trace('>', p, size);
    return io->send(io->context, p, size);
}

static zoib_result receive(void *ctx, uint8_t *p, size_t capacity, unsigned timeout,
                           size_t *received)
{
    struct stream *s = ctx;
    const struct zoib_io *io = &s->midi.io;
    size_t count = 0;
    zoib_result rv = io->receive(io->context, p, capacity, timeout, &count);
    if (rv != ZOIB_OK) {
        return rv;
    }
    if (count == 0 || count > capacity) {
        return ZOIB_EIO;
    }
    trace('<', p, count);
    *received = count;
    return ZOIB_OK;
}

static const struct midi_backend *backend(const char *name, size_t length)
{
    if (strlen(default_midi.name) == length && !strncmp(name, default_midi.name, length)) {
        return &default_midi;
    }
    fprintf(stderr, "error: MIDI backend '%.*s' not built in\n", (int)length, name);
    return NULL;
}

zoib_result midi_list(const char *name)
{
    const struct midi_backend *ops = backend(name, strlen(name));
    return ops ? ops->list() : ZOIB_ENOTSUP;
}

zoib_result midi_open_backend(struct midi *m, const char *path, size_t scheme)
{
    const struct midi_backend *ops = backend(path, scheme);
    return ops ? ops->open(m, path + scheme + 1) : ZOIB_ENOTSUP;
}

zoib_result stream_open(struct stream *s, const char *path, struct zoib_io *io)
{
    zoib_result rv = midi_open(&s->midi, path);
    if (rv != ZOIB_OK) {
        return rv;
    }
    *io = s->verbose ? (struct zoib_io){ s, transmit, receive } : s->midi.io;
    return ZOIB_OK;
}

zoib_result stream_close(struct stream *s)
{
    return s->midi.close(s->midi.io.context);
}
