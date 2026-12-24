#define _POSIX_C_SOURCE 200809L
#include "platform.h"
#include <limits.h>

/* The audio runner owns the process and its signal handlers. Resolve the
 * installed sibling, never a program on PATH or in the caller's directory. */
int live(char **a)
{
    if (!strcmp(a[1], "list")) {
        a[1] = "--list";
    } else {
        ++a;
    }
    char path[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", path, sizeof path);
    if (len < 0) {
        perror("/proc/self/exe");
        return 1;
    }
    if ((size_t)len >= sizeof path - sizeof "zmod-live") {
        fputs("error: executable path too long\n", stderr);
        return 1;
    }
    path[len] = 0;
    strcpy(strrchr(path, '/') + 1, "zmod-live");
    a[0] = "zoib live run";
    execv(path, a);
    perror(path);
    return 1;
}
