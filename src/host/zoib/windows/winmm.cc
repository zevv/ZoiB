/* WinMM owns queued headers. Callbacks only publish completion; the CLI
 * thread alone calls the driver, including during reset and close. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include "stream.h"
#include "platform.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

constexpr int BUFFERS = 16, SEND_TIMEOUT = 10000;
struct buffer {
    MIDIHDR header;
    char data[256];
};

struct winmm {
    HMIDIIN in;
    HMIDIOUT out;
    HANDLE received, sent;
    CRITICAL_SECTION lock;
    struct buffer rx[BUFFERS], tx;
    MIDIHDR *ready[BUFFERS];
    unsigned head, count;
    size_t offset;
    const char *fault;
    int tx_prepared;
};

static zoib_result midi_error(const char *op, MMRESULT rc)
{
    char text[MAXERRORLENGTH];
    MMRESULT bad = !strncmp(op, "midiIn", 6) ? midiInGetErrorTextA(rc, text, sizeof text) :
                                              midiOutGetErrorTextA(rc, text, sizeof text);
    fprintf(stderr, "%s: %s (%u)\n", op, bad ? "WinMM error" : text, rc);
    return ZOIB_EIO;
}

static zoib_result windows_error(const char *op)
{
    fprintf(stderr, "%s: Windows error %lu\n", op, GetLastError());
    return ZOIB_EIO;
}

static zoib_result wait_error(const char *op, DWORD wait)
{
    if (wait == WAIT_FAILED) {
        return windows_error(op);
    }
    fprintf(stderr, "%s: unexpected wait result %lu\n", op, wait);
    return ZOIB_EIO;
}

static zoib_result stdout_error(void)
{
    fputs("WinMM device list: cannot write stdout\n", stderr);
    return ZOIB_EIO;
}

static zoib_result port(const char *direction, UINT id, const WCHAR *name)
{
    char text[4 * MAXPNAMELEN];
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, text, sizeof text, nullptr, nullptr))
        return windows_error("WideCharToMultiByte");
    return printf("%s\t%u\t%s\n", direction, id, text) < 0 ? stdout_error() : ZOIB_OK;
}

static zoib_result list(void)
{
    UINT inputs = midiInGetNumDevs(), outputs = midiOutGetNumDevs();
    for (UINT i = 0; i < inputs; ++i) {
        MIDIINCAPSW caps;
        MMRESULT rc = midiInGetDevCapsW(i, &caps, sizeof caps);
        if (rc) {
            return midi_error("midiInGetDevCaps", rc);
        }
        zoib_result rv = port("input", i, caps.szPname);
        if (rv != ZOIB_OK) return rv;
    }
    for (UINT i = 0; i < outputs; ++i) {
        MIDIOUTCAPSW caps;
        MMRESULT rc = midiOutGetDevCapsW(i, &caps, sizeof caps);
        if (rc) {
            return midi_error("midiOutGetDevCaps", rc);
        }
        zoib_result rv = port("output", i, caps.szPname);
        if (rv != ZOIB_OK) return rv;
    }
    return fflush(stdout) == EOF ? stdout_error() : ZOIB_OK;
}

static void CALLBACK input_cb(HMIDIIN in, UINT msg, DWORD_PTR ctx, DWORD_PTR data, DWORD_PTR time)
{
    (void)in;
    (void)time;
    /* Replies are SysEx only. Ignore unrelated channel and realtime events. */
    if (msg != MIM_LONGDATA && msg != MIM_LONGERROR && msg != MIM_ERROR && msg != MIM_CLOSE) {
        return;
    }
    struct winmm *m = (struct winmm *)ctx;
    MIDIHDR *h = (MIDIHDR *)data;
    EnterCriticalSection(&m->lock);
    if (!m->fault) {
        if (msg == MIM_CLOSE) {
            m->fault = "device closed";
        } else if (msg != MIM_LONGDATA || !h || h->dwBytesRecorded > h->dwBufferLength) {
            m->fault = "invalid MIDI input";
        } else if (m->count == BUFFERS - 1) {
            m->fault = "input buffers exhausted; possible data loss";
        } else {
            m->ready[(m->head + m->count) % BUFFERS] = h;
            ++m->count;
        }
    }
    LeaveCriticalSection(&m->lock);
    SetEvent(m->received);
}

static void CALLBACK output_cb(HMIDIOUT out, UINT msg, DWORD_PTR ctx, DWORD_PTR data, DWORD_PTR time)
{
    (void)out;
    (void)data;
    (void)time;
    if (msg == MOM_DONE) {
        SetEvent(((struct winmm *)ctx)->sent);
    }
}

static zoib_result send_event(void *ctx, const uint8_t *p, size_t size)
{
    struct winmm *m = (struct winmm *)ctx;
    if (!p) {
        return ZOIB_EINVAL;
    }
    /* A service can attempt cleanup after an I/O failure. Never overwrite
     * a previous SysEx still owned by the driver, even after timeout. */
    if (m->tx_prepared) {
        fputs("WinMM output: previous SysEx still prepared\n", stderr);
        return ZOIB_EIO;
    }
    if (size == 3 && (p[0] & 0xf0) == 0xb0) {
        DWORD msg = (DWORD)p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16;
        MMRESULT rc = midiOutShortMsg(m->out, msg);
        return rc ? midi_error("midiOutShortMsg", rc) : ZOIB_OK;
    }
    if (size < 2 || size > sizeof m->tx.data || p[0] != 0xf0 || p[size - 1] != 0xf7) {
        return ZOIB_EINVAL;
    }
    MIDIHDR *h = &m->tx.header;
    memcpy(m->tx.data, p, size);
    *h = (MIDIHDR){ .lpData = m->tx.data, .dwBufferLength = (DWORD)size };
    MMRESULT rc = midiOutPrepareHeader(m->out, h, sizeof *h);
    if (rc) {
        return midi_error("midiOutPrepareHeader", rc);
    }
    m->tx_prepared = 1;
    rc = midiOutLongMsg(m->out, h, sizeof *h);
    if (rc) {
        return midi_error("midiOutLongMsg", rc);
    }
    /* On failure, close resets pending output before releasing storage. */
    DWORD wait = WaitForSingleObject(m->sent, SEND_TIMEOUT);
    if (wait == WAIT_TIMEOUT) {
        fputs("WinMM output: timeout\n", stderr);
        return ZOIB_ETIMEDOUT;
    }
    if (wait != WAIT_OBJECT_0) {
        return wait_error("WinMM output wait", wait);
    }
    rc = midiOutUnprepareHeader(m->out, h, sizeof *h);
    if (rc) {
        return midi_error("midiOutUnprepareHeader", rc);
    }
    m->tx_prepared = 0;
    return ZOIB_OK;
}

static zoib_result receive(void *ctx, uint8_t *p, size_t capacity, unsigned timeout,
                           size_t *received)
{
    if (!p || !capacity || !received) {
        return ZOIB_EINVAL;
    }
    struct winmm *m = (struct winmm *)ctx;
    ULONGLONG start = GetTickCount64();
    unsigned empty = 0;
    for (;;) {
        EnterCriticalSection(&m->lock);
        const char *fault = m->fault;
        MIDIHDR *h = m->count ? m->ready[m->head] : nullptr;
        LeaveCriticalSection(&m->lock);
        if (fault) {
            fprintf(stderr, "WinMM input: %s\n", fault);
            return ZOIB_EIO;
        }
        if (h) {
            size_t n = h->dwBytesRecorded - m->offset;
            if (n > capacity) {
                n = capacity;
            }
            memcpy(p, h->lpData + m->offset, n);
            m->offset += n;
            if (m->offset == h->dwBytesRecorded) {
                EnterCriticalSection(&m->lock);
                m->head = (m->head + 1) % BUFFERS;
                --m->count;
                LeaveCriticalSection(&m->lock);
                m->offset = 0;
                h->dwBytesRecorded = 0;
                MMRESULT rc = midiInAddBuffer(m->in, h, sizeof *h);
                if (rc) {
                    return midi_error("midiInAddBuffer", rc);
                }
            }
            if (n) {
                *received = n;
                return ZOIB_OK;
            }
            /* Drain queued empty headers even when polling, but recheck the
             * deadline if the driver keeps supplying empty completions. */
            if (++empty == BUFFERS) {
                if (GetTickCount64() - start >= timeout) {
                    return ZOIB_ETIMEDOUT;
                }
                empty = 0;
            }
            continue;
        }
        ULONGLONG elapsed = GetTickCount64() - start;
        if (elapsed >= timeout) {
            return ZOIB_ETIMEDOUT;
        }
        ULONGLONG remaining = timeout - elapsed;
        DWORD interval = remaining >= INFINITE ? INFINITE - 1 : (DWORD)remaining;
        DWORD wait = WaitForSingleObject(m->received, interval);
        if (wait == WAIT_TIMEOUT) {
            if (interval == remaining) {
                return ZOIB_ETIMEDOUT;
            }
        } else if (wait != WAIT_OBJECT_0) {
            return wait_error("WinMM input wait", wait);
        }
    }
}

static void remember(zoib_result *first, zoib_result result)
{
    if (*first == ZOIB_OK) {
        *first = result;
    }
}

static zoib_result close_midi(void *ctx)
{
    struct winmm *m = (struct winmm *)ctx;
    zoib_result result = ZOIB_OK;
    if (m->in) {
        MMRESULT rc = midiInReset(m->in);
        if (rc) {
            remember(&result, midi_error("midiInReset", rc));
        }
        for (unsigned i = 0; i < BUFFERS; ++i) {
            MIDIHDR *h = &m->rx[i].header;
            if (h->dwFlags & MHDR_PREPARED) {
                rc = midiInUnprepareHeader(m->in, h, sizeof *h);
                if (rc) {
                    remember(&result, midi_error("midiInUnprepareHeader", rc));
                }
            }
        }
        rc = midiInClose(m->in);
        if (rc) {
            remember(&result, midi_error("midiInClose", rc));
        } else {
            m->in = nullptr;
        }
    }
    if (m->out) {
        MIDIHDR *h = &m->tx.header;
        if (m->tx_prepared) {
            MMRESULT rc = midiOutReset(m->out);
            if (rc) {
                remember(&result, midi_error("midiOutReset", rc));
            }
            rc = midiOutUnprepareHeader(m->out, h, sizeof *h);
            if (rc) {
                remember(&result, midi_error("midiOutUnprepareHeader", rc));
            } else {
                m->tx_prepared = 0;
            }
        }
        MMRESULT rc = midiOutClose(m->out);
        if (rc) {
            remember(&result, midi_error("midiOutClose", rc));
        } else {
            m->out = nullptr;
        }
    }
    /* Never free a callback context still owned by a failed driver. */
    if (!m->in && !m->out) {
        if (m->received && !CloseHandle(m->received)) {
            remember(&result, windows_error("CloseHandle (WinMM input event)"));
        }
        if (m->sent && !CloseHandle(m->sent)) {
            remember(&result, windows_error("CloseHandle (WinMM output event)"));
        }
        DeleteCriticalSection(&m->lock);
        free(m);
    }
    return result;
}

static const char *device_id(const char *s, UINT *id)
{
    if (*s < '0' || *s > '9') {
        return nullptr;
    }
    char *end;
    unsigned long n = strtoul(s, &end, 10);
    if (n >= UINT_MAX) { /* also reject MIDI_MAPPER */
        return nullptr;
    }
    *id = (UINT)n;
    return end;
}

const struct midi_backend midi_backends[] = { { MIDI_DEFAULT, list }, {0} };

zoib_result midi_open(struct midi *stream, const char *path, int verbose)
{
    (void)verbose;
    const char prefix[] = MIDI_DEFAULT ":";
    if (!path || !*path) {
        fputs("error: no MIDI device specified (--dev or ZOIB_DEV)\n", stderr);
        return ZOIB_EINVAL;
    }
    const char *address = strncmp(path, prefix, sizeof prefix - 1) ? "" : path + sizeof prefix - 1;
    UINT in, out;
    const char *comma = device_id(address, &in);
    const char *end = comma && *comma == ',' ? device_id(comma + 1, &out) : nullptr;
    if (!end || *end) {
        fputs("error: expected --dev " MIDI_FORMAT "\n", stderr);
        return ZOIB_EINVAL;
    }
    MMRESULT rc;
    struct winmm *m = (struct winmm *)calloc(1, sizeof *m);
    if (!m) {
        fputs("WinMM: cannot allocate stream\n", stderr);
        return ZOIB_ENOMEM;
    }
    zoib_result result;
    InitializeCriticalSection(&m->lock);
    m->received = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (!m->received) {
        result = windows_error("CreateEvent (WinMM input)");
        goto fail;
    }
    m->sent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (!m->sent) {
        result = windows_error("CreateEvent (WinMM output)");
        goto fail;
    }
    HMIDIIN input;
    rc = midiInOpen(&input, in, (DWORD_PTR)input_cb, (DWORD_PTR)m, CALLBACK_FUNCTION);
    if (rc) {
        result = midi_error("midiInOpen", rc);
        goto fail;
    }
    m->in = input;
    HMIDIOUT output;
    rc = midiOutOpen(&output, out, (DWORD_PTR)output_cb, (DWORD_PTR)m, CALLBACK_FUNCTION);
    if (rc) {
        result = midi_error("midiOutOpen", rc);
        goto fail;
    }
    m->out = output;
    for (unsigned i = 0; i < BUFFERS; ++i) {
        MIDIHDR *h = &m->rx[i].header;
        h->lpData = m->rx[i].data;
        h->dwBufferLength = sizeof m->rx[i].data;
        rc = midiInPrepareHeader(m->in, h, sizeof *h);
        if (rc) {
            result = midi_error("midiInPrepareHeader", rc);
            goto fail;
        }
        rc = midiInAddBuffer(m->in, h, sizeof *h);
        if (rc) {
            result = midi_error("midiInAddBuffer", rc);
            goto fail;
        }
    }
    rc = midiInStart(m->in);
    if (rc) {
        result = midi_error("midiInStart", rc);
        goto fail;
    }
    *stream = { { .context = m, .send = send_event, .receive = receive }, close_midi };
    return ZOIB_OK;
fail:
    (void)close_midi(m);
    return result;
}
