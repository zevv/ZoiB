/*
 * Run one module on a selected audio backend. The audio callback owns the process loop;
 * the foreground handles knob changes and shutdown.
 */

#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "audio.h"
#include "platform.h"

static atomic_int interrupted;

static void interrupt(int sig)
{
    (void)sig;

    atomic_store(&interrupted, 1);
}


/* Module listing */

static int host_error(const char *action, zoib_result rc)
{
    fprintf(stderr, "%s: %s\n", action,
            rc == ZOIB_ENOMEM ? "could not allocate bridge buffers" : zhost_error(rc));

    return 1;
}

int live_list(void)
{
    int n;
    zoib_result rc = zhost_catalog_count(&n);

    if (rc != ZOIB_OK) {
        return host_error("registry", rc);
    }

    for (int i = 0; i < n; ++i) {
        const char *name;
        const char *help;
        const char *dir;
        const char *kind;
        int fid;
        int cat;
        int opts;
        int jacks;

        rc = zhost_fid_at(i, &fid);
        if (rc != ZOIB_OK) {
            return host_error("registry", rc);
        }

        rc = zhost_module_info(fid, &name, &help, &cat, &opts, &jacks);
        if (rc != ZOIB_OK) {
            return host_error("module metadata", rc);
        }

        printf("%d %s", fid, name ? name : "(unnamed module)");
        if (help && *help) {
            printf(": %s", help);
        }

        putchar('\n');

        for (int j = 0; j < opts; ++j) {
            int count;
            int def;

            rc = zhost_option_info(fid, j, &name, &help, &count, &def);
            if (rc != ZOIB_OK) {
                return host_error("option metadata", rc);
            }

            printf("  option %d %s (default %d):", j, name ? name : "", def);

            for (int k = 0; k < count; ++k) {
                rc = zhost_option_value_name(fid, j, k, &name);

                if (rc != ZOIB_OK) {
                    return host_error("option value metadata", rc);
                }

                printf(" %d=%s", k, name ? name : "");
            }

            putchar('\n');
        }

        for (int j = 0; j < jacks; ++j) {
            int when;
            int mask;

            rc = zhost_jack_info(fid, j, &name, &help, &dir, &kind, &when, &mask);
            if (rc != ZOIB_OK) {
                return host_error("jack metadata", rc);
            }

            printf("  jack %d %s %s: %s", j, kind, dir, name ? name : "");
            if (mask) {
                printf(" (option %d:", when);

                for (int value = 0; mask; ++value, mask >>= 1) {
                    if (mask & 1) {
                        printf(" %d", value);
                    }
                }

                putchar(')');
            }

            putchar('\n');
        }
    }

    return 0;
}


/* Command input */

static bool number(const char *text, char **end, int max, int *out)
{
    if (*text < '0' || *text > '9') {
        return false;
    }

    errno = 0;

    long n = strtol(text, end, 10);
    if (errno || n > max) {
        return false;
    }

    *out = (int)n;
    return true;
}

int live_setting(const char *text, int knob, struct live_setting *s)
{
    char *end;
    struct live_setting parsed = { .knob = knob };

    if (!number(text, &end, knob ? INT_MAX : ZOIA_NOPTS - 1, &parsed.index) || *end != '=' ||
        !number(end + 1, &end, knob ? UINT16_MAX : INT_MAX, &parsed.value) || *end) {
        return false;
    }

    *s = parsed;
    return true;
}

static bool command(struct live_bridge *b, const char *line)
{
    struct live_setting s;

    if (!strcmp(line, "quit")) {
        return true;
    }

    if (!strncmp(line, "knob ", 5) && live_setting(line + 5, 1, &s)) {
        zoib_result rc = live_set_knob(b, s.index, s.value);
        if (rc != ZOIB_OK) {
            host_error("knob", rc);
        }
    } else if (*line) {
        fputs("stdin: expected 'knob INDEX=VALUE' or 'quit'\n", stderr);
    }

    return false;
}

static int monitor(struct runner *r, int input_fd, const char *label)
{
    struct pollfd input = { .fd = input_fd, .events = POLLIN };
    char line[80];
    size_t len = 0;
    bool discard = false;

    while (!atomic_load(&interrupted) && !atomic_load(&r->disconnected) &&
           atomic_load(&r->bridge.fault) == ZOIB_OK && !atomic_load(&r->bridge.bad_rate)) {
        char data[256];
        int ready = poll(&input, 1, 50);

        if (ready < 0 && errno != EINTR) {
            perror("poll stdin");
            return 1;
        }

        if (ready <= 0) {
            continue;
        }

        /* Unbuffered reads: a pipe may supply only part of a line. EOF
         * disables controls, not streaming (e.g. stdin from /dev/null). */
        ssize_t n = read(input.fd, data, sizeof data);

        if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
            continue;
        }

        if (n <= 0) {
            if (n < 0 && errno != EBADF) {
                perror("read stdin; controls disabled");
            }

            input.fd = -1;
        }

        for (ssize_t i = 0; i < (n > 0 ? n : 1); ++i) {
            char c = n > 0 ? data[i] : '\n';

            if (c == '\n') {
                if (len && line[len - 1] == '\r') {
                    --len;
                }

                line[len] = '\0';
                if (discard) {
                    fputs("stdin: invalid or overlong command\n", stderr);
                } else if (command(&r->bridge, line)) {
                    return 0;
                }

                len = 0;
                discard = false;
            } else if (!c || len == sizeof line - 1) {
                discard = true;
            } else if (!discard) {
                line[len++] = c;
            }
        }
    }

    unsigned rate = atomic_load(&r->bridge.bad_rate);
    if (rate) {
        fprintf(stderr, "%s rate is %u Hz; ZMODs require %u Hz\n", label,
                rate == UINT_MAX ? 0 : rate, LIVE_RATE);

        return 1;
    }

    zoib_result fault = atomic_load(&r->bridge.fault);
    if (fault != ZOIB_OK) {
        return host_error("processing", fault);
    }

    if (atomic_load(&r->disconnected)) {
        fprintf(stderr, "%s server disconnected\n", label);
        return 1;
    }

    return 0;
}


const struct audio_backend *live_backend(const char *name)
{
    return !strcmp(name, jack_audio.name) ? &jack_audio : NULL;
}

static int run(struct runner *r, const char *name, const struct audio_backend *ops)
{
    struct sigaction action = { .sa_handler = interrupt };
    int input_fd = fcntl(STDIN_FILENO, F_GETFD) < 0 ? -1 : STDIN_FILENO;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) || sigaction(SIGTERM, &action, NULL)) {
        perror("sigaction");
        return 1;
    }

    zoib_result rc = ops->open(r, name);
    int result = rc == ZOIB_OK ? monitor(r, input_fd, ops->label) : 1;

    if (r->audio) {
        rc = ops->close(r);
        if (rc != ZOIB_OK && result == 0) {
            result = 1;
        }
    }

    return result;
}


/* Command line */

int live_run(const struct live_args *args)
{
    int opts[ZOIA_NOPTS], nopts = 0;
    for (int i = 0; i < ZOIA_NOPTS; ++i) opts[i] = -1;
    for (int i = 0; i < args->count; ++i) {
        const struct live_setting *s = &args->settings[i];
        if (s->knob) continue;
        opts[s->index] = s->value;
        if (s->index >= nopts) nopts = s->index + 1;
    }

    static struct runner r;
    zoib_result rc = live_init(&r.bridge, args->fid, opts, nopts);
    if (rc != ZOIB_OK) {
        host_error("create module", rc);
        return rc == ZOIB_EINVAL ? 2 : 1;
    }
    int result;
    for (int i = 0; i < args->count; ++i) {
        const struct live_setting *s = &args->settings[i];
        if (!s->knob) continue;
        rc = live_set_knob(&r.bridge, s->index, s->value);

        if (rc != ZOIB_OK) {
            host_error("knob override", rc);
            result = 2;
            goto destroy;
        }
    }

    char default_name[32];

    snprintf(default_name, sizeof default_name, "zmod-%d", args->fid);
    result = run(&r, args->name ? args->name : default_name, args->backend);

destroy:
    /* A failed backend close may leave callbacks using the runner and bridge. */
    if (!r.audio) {
        live_destroy(&r.bridge);
    }
    return result;
}
