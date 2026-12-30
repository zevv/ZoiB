/* Console input and inherited pipes can both block in ReadFile even when
 * their handles signal. Keep one read outstanding across observation ticks.
 * The CLI owns stdin for its lifetime; never read ahead past a quit command. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "input.h"
#include <stdio.h>
#include <string.h>

static struct {
    HANDLE request, ready;
    int pending;
    DWORD size, error;
    char data[INPUT_SIZE];
} reader;

static DWORD WINAPI read_stdin(void *unused)
{
    (void)unused;
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    int console = GetConsoleMode(in, &mode);
    while (WaitForSingleObject(reader.request, INFINITE) == WAIT_OBJECT_0) {
        if (!ReadFile(in, reader.data, sizeof reader.data, &reader.size, nullptr)) {
            reader.error = GetLastError();
            if (reader.error == ERROR_BROKEN_PIPE || reader.error == ERROR_HANDLE_EOF) {
                reader.error = 0;
            }
            reader.size = 0;
        } else if (console && reader.size && reader.data[0] == 26) {
            reader.size = 0; /* Ctrl-Z */
        }
        SetEvent(reader.ready);
        if (!reader.size) {
            break;
        }
    }
    return 0;
}

zoib_result input_read(char *buf, unsigned timeout, unsigned *out)
{
    if (!buf || !out) {
        return ZOIB_EINVAL;
    }
    DWORD result;
    if (!reader.request) {
        reader.request = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        reader.ready = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        if (!reader.request || !reader.ready) {
            goto fail;
        }
        HANDLE thread = CreateThread(nullptr, 0, read_stdin, nullptr, 0, nullptr);
        if (!thread) {
            goto fail;
        }
        CloseHandle(thread);
    }
    if (!reader.pending) {
        if (!SetEvent(reader.request)) {
            goto fail;
        }
        reader.pending = 1;
    }
    result = WaitForSingleObject(reader.ready, timeout);
    if (result == WAIT_TIMEOUT) {
        return ZOIB_ETIMEDOUT;
    }
    if (result != WAIT_OBJECT_0) {
        goto fail;
    }
    reader.pending = 0;
    if (reader.error) {
        SetLastError(reader.error);
        goto fail;
    }
    memcpy(buf, reader.data, reader.size);
    *out = (unsigned)reader.size;
    return ZOIB_OK;
fail:
    fprintf(stderr, "stdin: Windows error %lu\n", GetLastError());
    return ZOIB_EIO;
}
