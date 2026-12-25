/* No pedal or MIDI port. Substitute the driver, keep real Windows events,
 * callbacks, buffer lifetimes and timed stdin. */
#define _WINMM_
#include "windows/winmm.c"
#include "input.h"
#include <assert.h>

static unsigned queued, prepared, sent, output_resets;
static int fail_start, fail_add, fail_send;

MMRESULT WINAPI midiInOpen(HMIDIIN *in, UINT id, DWORD_PTR cb, DWORD_PTR ctx, DWORD flags)
{
    assert(id == 2 && cb == (DWORD_PTR)input_cb && flags == CALLBACK_FUNCTION);
    *in = (HMIDIIN)ctx;
    return 0;
}

MMRESULT WINAPI midiOutOpen(HMIDIOUT *out, UINT id, DWORD_PTR cb, DWORD_PTR ctx, DWORD flags)
{
    assert(id == 10 && cb == (DWORD_PTR)output_cb && flags == CALLBACK_FUNCTION);
    *out = (HMIDIOUT)ctx;
    return 0;
}

MMRESULT WINAPI midiInPrepareHeader(HMIDIIN in, MIDIHDR *h, UINT size)
{
    assert(in && size == sizeof *h && !h->dwFlags);
    h->dwFlags = MHDR_PREPARED;
    ++prepared;
    return 0;
}

MMRESULT WINAPI midiInAddBuffer(HMIDIIN in, MIDIHDR *h, UINT size)
{
    assert(in && size == sizeof *h && !h->dwBytesRecorded && h->dwFlags == MHDR_PREPARED);
    if (fail_add) {
        return MMSYSERR_ERROR;
    }
    h->dwFlags |= MHDR_INQUEUE;
    ++queued;
    return 0;
}

static void deliver(struct winmm *m, unsigned i, const char *bytes)
{
    MIDIHDR *h = &m->rx[i].header;
    assert(h->dwFlags & MHDR_INQUEUE);
    --queued;
    h->dwFlags = MHDR_PREPARED;
    h->dwBytesRecorded = strlen(bytes);
    memcpy(h->lpData, bytes, h->dwBytesRecorded);
    input_cb(m->in, MIM_LONGDATA, (DWORD_PTR)m, (DWORD_PTR)h, 0);
}

MMRESULT WINAPI midiInStart(HMIDIIN in)
{
    assert(in && queued == BUFFERS);
    return fail_start ? MMSYSERR_ERROR : MMSYSERR_NOERROR;
}
MMRESULT WINAPI midiInReset(HMIDIIN in)
{
    struct winmm *m = (void *)in;
    for (unsigned i = 0; i < BUFFERS; ++i) {
        if (m->rx[i].header.dwFlags & MHDR_INQUEUE) {
            deliver(m, i, "");
        }
    }
    return 0;
}
MMRESULT WINAPI midiInUnprepareHeader(HMIDIIN in, MIDIHDR *h, UINT size)
{
    assert(in && size == sizeof *h && h->dwFlags == MHDR_PREPARED);
    --prepared;
    h->dwFlags = 0;
    return 0;
}
MMRESULT WINAPI midiInClose(HMIDIIN in) { assert(in && !queued && !prepared); return 0; }
MMRESULT WINAPI midiOutClose(HMIDIOUT out)
{
    struct winmm *m = (void *)out;
    assert(!m->tx.header.dwFlags);
    return 0;
}
MMRESULT WINAPI midiOutShortMsg(HMIDIOUT out, DWORD msg) { assert(out && msg == 0x413fb1); return 0; }
MMRESULT WINAPI midiOutPrepareHeader(HMIDIOUT out, MIDIHDR *h, UINT n)
{
    assert(out && n == sizeof *h && !h->dwFlags);
    h->dwFlags = MHDR_PREPARED;
    return 0;
}
MMRESULT WINAPI midiOutUnprepareHeader(HMIDIOUT out, MIDIHDR *h, UINT n)
{
    assert(out && n == sizeof *h && (h->dwFlags & MHDR_PREPARED));
    assert(!(h->dwFlags & MHDR_INQUEUE));
    h->dwFlags = 0;
    return 0;
}
MMRESULT WINAPI midiOutLongMsg(HMIDIOUT out, MIDIHDR *h, UINT n)
{
    assert(out && n == sizeof *h && h->dwFlags == MHDR_PREPARED);
    assert(h->dwBufferLength == 3 && !memcmp(h->lpData, "\xf0\x01\xf7", 3));
    ++sent;
    if (fail_send) {
        h->dwFlags |= MHDR_INQUEUE; /* failure leaves acceptance ambiguous */
        return MMSYSERR_ERROR;
    }
    h->dwFlags |= MHDR_DONE;
    output_cb(out, MOM_DONE, (DWORD_PTR)out, (DWORD_PTR)h, 0);
    return 0;
}
MMRESULT WINAPI midiOutReset(HMIDIOUT out)
{
    struct winmm *m = (void *)out;
    MIDIHDR *h = &m->tx.header;
    assert(fail_send && h->dwFlags == (MHDR_PREPARED | MHDR_INQUEUE));
    assert(h->dwBufferLength == 3 && !memcmp(h->lpData, "\xf0\x01\xf7", 3));
    ++output_resets;
    h->dwFlags = MHDR_PREPARED | MHDR_DONE;
    output_cb(out, MOM_DONE, (DWORD_PTR)out, (DWORD_PTR)h, 0);
    return 0;
}

static void midi_test(void)
{
    struct midi midi;
    assert(midi_open(&midi, NULL, 0) == ZOIB_EINVAL);
    assert(midi_open(&midi, "2,10", 0) == ZOIB_EINVAL);
    assert(midi_open(&midi, "winmm:2,10x", 0) == ZOIB_EINVAL);
    fail_start = 1;
    assert(midi_open(&midi, "winmm:2,10", 0) == ZOIB_EIO);
    assert(!queued && !prepared);
    fail_start = 0;

    assert(midi_open(&midi, "winmm:2,10", 0) == ZOIB_OK);
    struct winmm *m = midi.io.context;
    uint8_t bytes[10], msg[] = { 0xf0, 1, 0xf7 };
    assert(midi.io.send(m, (uint8_t[]){0xb1, 63, 65}, 3) == ZOIB_OK);
    assert(midi.io.send(m, msg, sizeof msg) == ZOIB_OK && sent == 1);
    deliver(m, 0, "abc");
    deliver(m, 1, "def");
    size_t received = SIZE_MAX;
    assert(midi.io.receive(m, bytes, 2, 100, &received) == ZOIB_OK);
    assert(received == 2 && queued == BUFFERS - 2);
    assert(midi.io.receive(m, bytes + 2, 8, 100, &received) == ZOIB_OK && received == 1);
    assert(midi.io.receive(m, bytes + 3, 7, 100, &received) == ZOIB_OK && received == 3);
    assert(!memcmp(bytes, "abcdef", 6) && queued == BUFFERS);
    deliver(m, 0, "");
    received = SIZE_MAX;
    assert(midi.io.receive(m, bytes, sizeof bytes, 10, &received) == ZOIB_ETIMEDOUT);
    assert(received == SIZE_MAX && queued == BUFFERS);
    for (unsigned i = 0; i < BUFFERS; ++i) {
        deliver(m, i, "x");
    }
    assert(midi.io.receive(m, bytes, sizeof bytes, 10, &received) == ZOIB_EIO);
    assert(received == SIZE_MAX);
    assert(midi.close(m) == ZOIB_OK);

    assert(midi_open(&midi, "winmm:2,10", 0) == ZOIB_OK);
    m = midi.io.context;
    deliver(m, 0, "x");
    fail_add = 1;
    assert(midi.io.receive(m, bytes, sizeof bytes, 10, &received) == ZOIB_EIO);
    assert(received == SIZE_MAX);
    fail_add = 0;
    assert(midi.close(m) == ZOIB_OK);

    assert(midi_open(&midi, "winmm:2,10", 0) == ZOIB_OK);
    m = midi.io.context;
    fail_send = 1;
    assert(midi.io.send(m, msg, sizeof msg) == ZOIB_EIO && sent == 2);
    msg[1] = 2;
    assert(midi.io.send(m, msg, sizeof msg) == ZOIB_EIO && sent == 2);
    assert(midi.close(m) == ZOIB_OK && output_resets == 1);
}

int main(void)
{
    assert(platform_init());
    struct stream stream = {0};
    struct zoib_io io;
    assert(stream_open(&stream, "winmm:2,10", &io) == ZOIB_OK);
    uint64_t before, after;
    assert(io.monotonic_ms(io.context, &before) == ZOIB_OK);
    assert(io.delay_ms(io.context, 1) == ZOIB_OK);
    assert(io.monotonic_ms(io.context, &after) == ZOIB_OK && after >= before);
    assert(stream_close(&stream) == ZOIB_OK);
    midi_test();
    HANDLE in, out;
    DWORD n;
    char buf[INPUT_SIZE];
    unsigned count = INPUT_SIZE + 1;
    assert(input_read(NULL, 10, &count) == ZOIB_EINVAL && count == INPUT_SIZE + 1);
    assert(input_read(buf, 10, NULL) == ZOIB_EINVAL);
    assert(CreatePipe(&in, &out, NULL, 0) && SetStdHandle(STD_INPUT_HANDLE, in));
    assert(input_read(buf, 10, &count) == ZOIB_ETIMEDOUT && count == INPUT_SIZE + 1);
    assert(input_read(buf, 10, &count) == ZOIB_ETIMEDOUT && count == INPUT_SIZE + 1);
    assert(WriteFile(out, "a\r\n", 3, &n, NULL) && n == 3);
    assert(input_read(buf, 2000, &count) == ZOIB_OK && count == 3);
    assert(!memcmp(buf, "a\r\n", 3));
    assert(CloseHandle(out));
    assert(input_read(buf, 2000, &count) == ZOIB_OK && count == 0);
    CloseHandle(in);
    /* stdout must not translate newlines or pixel values in a Y4M pipe. */
    assert(fwrite("\0\n\r\x1a\xff", 1, 5, stdout) == 5);
    puts("WinMM partial reads, timeout, I/O failures, teardown and timed stdin passed");
    return 0;
}
