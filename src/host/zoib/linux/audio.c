/* JACK commands are local to the CLI, not patch operations on the pedal. */
#include "graph.h"
#include "capture/capture.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static zoib_result audio_error(const char **problem, const char *message)
{
    *problem = message;
    return ZOIB_EIO; /* A local diagnostic, not a terminal session I/O error. */
}

zoib_result audio_command(struct editor *e, int n, char **args, const char **problem)
{
    if (n == 4 && !strcmp(args[1], "save")) {
        uint32_t ms;
        if (!patch_number(args[2], ZOIB_CAPTURE_MAX_MS, &ms) || !ms) {
            INVALID("audio save 1..10000 PATH (milliseconds)");
        }
        if (!e->capture) {
            return audio_error(problem, "audio off");
        }
        if (zoib_capture_save(e->capture, ms, args[3]) != ZOIB_OK) {
            int error = errno;
            if (error == ENODATA) {
                return audio_error(problem, "insufficient continuous audio");
            }
            if (error == ENOTCONN) {
                return audio_error(problem, "no route to capture input");
            }
            return audio_error(problem, strerror(error));
        }
        printf("wav %ums ", ms);
        print_label(args[3]);
        putchar('\n');
        return ZOIB_OK;
    }
    if (n == 2 && !strcmp(args[1], "start")) {
        if (!e->capture && zoib_capture_start(&e->capture) != ZOIB_OK) {
            return audio_error(problem, strerror(errno));
        }
    } else if (n == 2 && !strcmp(args[1], "stop")) {
        zoib_result rc = zoib_capture_stop(e->capture);
        e->capture = NULL;
        if (rc != ZOIB_OK) {
            return audio_error(problem, strerror(errno));
        }
    } else if (n != 2 || strcmp(args[1], "status")) {
        INVALID("audio start | status | save MS PATH | stop");
    }
    if (!e->capture) {
        puts("audio off");
        return ZOIB_OK;
    }
    struct zoib_capture_status s;
    if (zoib_capture_get_status(e->capture, &s) != ZOIB_OK) {
        return audio_error(problem, strerror(errno));
    }
    if (s.fault) {
        return audio_error(problem, strerror(s.fault));
    }
    printf("audio ");
    print_label(s.port_name);
    printf(" %uHz %s available %" PRIu64 "ms generation %" PRIu64 "\n", s.sample_rate,
           s.connected ? "connected" : "unconnected", (uint64_t)s.available_frames * 1000 / s.sample_rate, s.generation);
    return ZOIB_OK;
}
