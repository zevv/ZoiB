#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "platform.h"
#include "stream.h"
#include <stdlib.h>

static UINT original_cp;

static void restore_console(void)
{
    if (GetConsoleOutputCP() == CP_UTF8) SetConsoleOutputCP(original_cp);
}

int platform_init(void)
{
    /* Preserve LF and pixel bytes on stdout, including redirected Y4M. */
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) return 0;
    DWORD mode;
    if (GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode)) {
        original_cp = GetConsoleOutputCP();
        if (original_cp && original_cp != CP_UTF8 && !atexit(restore_console))
            SetConsoleOutputCP(CP_UTF8);
    }
    return 1;
}

zoib_result monotonic_ms(void *ctx, uint64_t *out)
{
    (void)ctx;
    *out = GetTickCount64();
    return ZOIB_OK;
}

zoib_result delay_ms(void *ctx, unsigned ms)
{
    (void)ctx;
    if (ms == INFINITE) {
        Sleep(ms - 1);
        ms = 1;
    }
    Sleep(ms);
    return ZOIB_OK;
}
