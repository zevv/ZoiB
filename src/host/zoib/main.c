#define _POSIX_C_SOURCE 200809L
#include "commands.h"
#include "nam.h"
#include "stream.h"
#include "graph.h"
#include "zoib.h"
#include <errno.h>
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int number(const char *text, int lo, int hi, int *out)
{
    char *end;
    long n = strtol(text, &end, 10);
    if (end == text || *end || n < lo || n > hi) {
        return 0;
    }
    *out = (int)n;
    return 1;
}

static void diagnose(const char *where, zoib_result rc)
{
    fprintf(stderr, "%s: %s (%u)\n", where, zoib_strerror(rc), (unsigned)rc);
}

static zoib_result flush_output(void)
{
    return fflush(stdout) || ferror(stdout) ? ZOIB_EIO : ZOIB_OK;
}

/* Local file errors already include the path. Read at most one extra byte
 * to detect growth since stat, before passing any data to the SDK. */
static zoib_result load(const char *path, size_t limit, struct zoib_blob *blob)
{
    int fd = open_input(path);
    local_stat st;
    if (fd < 0) {
        perror(path);
        return ZOIB_EINVAL;
    }
    int error = input_stat(fd, &st);
    if (error) {
        perror(path);
        close(fd);
        return ZOIB_EINVAL;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > limit) {
        fprintf(stderr, "%s: expected regular file of at most %zu bytes\n", path, limit);
        close(fd);
        return ZOIB_EINVAL;
    }
    size_t size = (size_t)st.st_size;
    uint8_t *bytes = malloc(size + 1);
    if (!bytes) {
        diagnose(path, ZOIB_ENOMEM);
        close(fd);
        return ZOIB_ENOMEM;
    }
    size_t got = 0;
    zoib_result rc = ZOIB_OK;
    while (got <= size) {
        ssize_t n = read(fd, bytes + got, size + 1 - got);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            perror(path);
            rc = ZOIB_EINVAL;
            break;
        }
        if (!n) {
            break;
        }
        got += (size_t)n;
    }
    if (rc == ZOIB_OK && got != size) {
        fprintf(stderr, "%s: size changed during read\n", path);
        rc = ZOIB_EINVAL;
    }
    if (close(fd) && rc == ZOIB_OK) {
        perror(path);
        rc = ZOIB_EINVAL;
    }
    if (rc != ZOIB_OK) {
        free(bytes);
        return rc;
    }
    *blob = (struct zoib_blob){ bytes, size };
    return ZOIB_OK;
}

static zoib_result save(const char *path, const uint8_t *bytes, size_t size, int exclusive)
{
    FILE *f = open_output(path, exclusive);
    if (!f) {
        perror(path);
        return ZOIB_EINVAL;
    }
    size_t n = fwrite(bytes, 1, size, f);
    if (fclose(f) || n != size) {
        fprintf(stderr, "%s: write failed\n", path);
        return ZOIB_EINVAL;
    }
    return ZOIB_OK;
}

static zoib_result print_package(void *ctx, const struct zoib_live_package *p)
{
    (void)ctx;
    return printf("%-8s %-8s %08x %6u bytes  crc %08x\n", p->name.text, p->kind.text,
                  p->base, p->size, p->crc) < 0 ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result status(zoib_session *s)
{
    struct zoib_status v;
    zoib_result rc = zoib_status(s, &v);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (printf("firmware %s, build ", v.version.text) < 0) {
        return ZOIB_EIO;
    }
    for (size_t i = 0; i < sizeof v.build_id; ++i) {
        if (printf("%02x", v.build_id[i]) < 0) {
            return ZOIB_EIO;
        }
    }
    if (printf(", runtime checksum %08x, arena [%08x, %08x), frames %u, errors %u, drops %u\n",
               v.runtime_checksum, v.arena_start, v.arena_end, v.frames, v.errors, v.drops) < 0) {
        return ZOIB_EIO;
    }
    rc = flush_output();
    return rc == ZOIB_OK ? zoib_packages(s, print_package, NULL) : rc;
}

/* Set the diagnostic location for a failure; NULL means it was already printed. */
static zoib_result install(zoib_session *s, int n, char **paths, const char **where)
{
    for (int i = 0; i < n; ++i) {
        struct zoib_blob blob;
        zoib_result rc = load(paths[i], ZOIB_PKG_FILE_LIMIT, &blob);
        if (rc != ZOIB_OK) {
            *where = NULL;
            return rc;
        }
        *where = paths[i];
        struct zoib_install_item item;
        rc = zoib_pkg_install(s, &blob, &item);
        free((void *)blob.bytes);
        if (rc != ZOIB_OK) {
            return rc;
        }
        const char *action;
        switch (item.action) {
        case ZOIB_UNCHANGED: action = "already active"; break;
        case ZOIB_LOADED: action = "loaded"; break;
        case ZOIB_REPLACED: action = "replaced"; break;
        default: return ZOIB_EBADMSG;
        }
        const struct zoib_live_package *p = &item.package;
        if (printf("%s: %s at %08x, %u bytes\n", p->name.text, action, p->base, p->size) < 0) {
            return ZOIB_EIO;
        }
        rc = flush_output();
        if (rc != ZOIB_OK) {
            return rc;
        }
    }
    return ZOIB_OK;
}

static zoib_result entry(void *ctx, const struct zoib_file *file)
{
    (void)ctx;
    return printf("%-12s %8u\n", file->name.text, file->size) < 0 ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result files(zoib_sd *sd, int n, char **args, const char **where)
{
    if (n == 1 && !strcmp(args[0], "ls")) {
        return zoib_sd_list(sd, entry, NULL);
    }
    if (n == 2 && !strcmp(args[0], "stat")) {
        struct zoib_file file;
        zoib_result rc = zoib_sd_stat(sd, args[1], &file);
        if (rc == ZOIB_OK && printf("%s: %u bytes\n", file.name.text, file.size) < 0) {
            rc = ZOIB_EIO;
        }
        return rc;
    }
    size_t transferred = 0;
    zoib_result rc;
    if (n == 3 && !strcmp(args[0], "get")) {
        uint8_t *bytes = malloc(ZOIB_SD_LIMIT);
        if (!bytes) {
            return ZOIB_ENOMEM;
        }
        rc = zoib_sd_get(sd, args[1], bytes, ZOIB_SD_LIMIT, &transferred);
        if (rc == ZOIB_OK) {
            rc = save(args[2], bytes, transferred, 1);
            if (rc != ZOIB_OK) {
                *where = NULL;
            }
        }
        free(bytes);
    } else if ((n == 2 || n == 3) && !strcmp(args[0], "put")) {
        struct zoib_blob data;
        rc = load(args[1], ZOIB_SD_LIMIT, &data);
        if (rc != ZOIB_OK) {
            *where = NULL;
            return rc;
        }
        const char *name = n == 3 ? args[2] : local_name(args[1]);
        rc = zoib_sd_put(sd, name, data.bytes, data.size, 1, &transferred);
        free((void *)data.bytes);
    } else {
        return ZOIB_EINVAL;
    }
    fprintf(stderr, "%zu bytes %s\n", transferred, rc == ZOIB_OK ? "transferred" : "confirmed before failure");
    return rc;
}

static zoib_result patches(zoib_session *session, zoib_patch *patch, int n, char **args, const char **where)
{
    if (!n) {
        return patch_session(patch, session);
    }
    if (n == 2 && !strcmp(args[0], "get")) {
        uint8_t bytes[ZOIB_PATCH_SIZE];
        zoib_result rc = zoib_patch_get(patch, bytes, sizeof bytes);
        if (rc == ZOIB_OK) {
            rc = save(args[1], bytes, sizeof bytes, 0);
            if (rc != ZOIB_OK) {
                *where = NULL;
            }
        }
        return rc;
    }
    if (n == 2 && !strcmp(args[0], "put")) {
        struct zoib_blob data;
        zoib_result rc = load(args[1], ZOIB_PATCH_SIZE, &data);
        if (rc != ZOIB_OK) {
            *where = NULL;
            return rc;
        }
        rc = zoib_patch_put(patch, data.bytes, data.size);
        free((void *)data.bytes);
        return rc;
    }
    return ZOIB_EINVAL;
}

static int key(const char *text, uint8_t *out)
{
    static const struct { const char *name; uint8_t key; } names[] = {
        {"page-left", 40}, {"page-right", 41}, {"back", 42}, {"shift", 43},
        {"encoder-push", 127}, {"encoder", 127}, {"push", 127},
        {"stomp-left", 126}, {"stomp-middle", 125}, {"stomp-right", 124}
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        if (!strcasecmp(text, names[i].name)) {
            *out = names[i].key;
            return 1;
        }
    }
    int n;
    if (!number(text, 0, 39, &n)) {
        return 0;
    }
    *out = (uint8_t)n;
    return 1;
}

static zoib_result panel_display(zoib_session *s, int text)
{
    zoib_display *d;
    zoib_result rc = zoib_display_create(s, &d);
    if (rc != ZOIB_OK) return rc;
    int changed;
    rc = zoib_display_poll(d, &changed);
    if (text) {
        if (rc == ZOIB_ENOSERVICE || rc == ZOIB_ENOTSUP) rc = ZOIB_OK;
        else if (rc == ZOIB_OK) rc = display_print(d);
    } else if (rc == ZOIB_OK) {
        struct zoib_frame frame;
        rc = zoib_display_frame(d, &frame);
        if (rc == ZOIB_OK) {
            char out[BRAILLE_BYTES];
            display_braille(&frame, out);
            if (fwrite(out, 1, sizeof out, stdout) != sizeof out) rc = ZOIB_EIO;
        }
    }
    zoib_display_destroy(d);
    return rc;
}

static zoib_result panel(zoib_session *s, unsigned channel, int n, char **a)
{
    if (!n) return panel_display(s, 0);
    if (n == 1 && !strcmp(a[0], "state")) {
        struct zoib_panel_state state;
        zoib_result rc = zoib_panel_snapshot(s, &state);
        if (rc != ZOIB_OK) return rc;
        if (printf("firmware %s, LED mode %u, handlers", state.version.text, state.mode) < 0) {
            return ZOIB_EIO;
        }
        for (size_t i = 0; i < sizeof state.handlers / sizeof *state.handlers; ++i) {
            if (printf(" %08x", state.handlers[i]) < 0) {
                return ZOIB_EIO;
            }
        }
        for (size_t i = 0; i < sizeof state.leds / sizeof *state.leds; ++i) {
            if (printf("%c%02x:%02x", i % 8 ? ' ' : '\n', state.leds[i].code, state.leds[i].level) < 0) {
                return ZOIB_EIO;
            }
        }
        if (puts("") < 0) return ZOIB_EIO;
        return panel_display(s, 1);
    }
    if (n == 2 && !strcmp(a[0], "stomp")) {
        char name[16];
        int length = snprintf(name, sizeof name, "stomp-%s", a[1]);
        if (length < 0 || (size_t)length >= sizeof name) {
            return ZOIB_EINVAL;
        }
        uint8_t code;
        return key(name, &code) ? zoib_panel_press(s, channel, &code, 1) : ZOIB_EINVAL;
    }
    if (n == 2 && !strcmp(a[0], "turn")) {
        int detents;
        return number(a[1], -64, 63, &detents) ? zoib_panel_turn(s, channel, detents) : ZOIB_EINVAL;
    }
    if (n == 2 && (!strcmp(a[0], "up") || !strcmp(a[0], "down"))) {
        uint8_t code;
        return key(a[1], &code) ? zoib_panel_key(s, channel, code, !strcmp(a[0], "down")) : ZOIB_EINVAL;
    }
    if (n == 2 && !strcmp(a[0], "bypass")) {
        if (!strcmp(a[1], "engage")) {
            return zoib_panel_bypass(s, channel, ZOIB_ENGAGE);
        }
        if (!strcmp(a[1], "bypass")) {
            return zoib_panel_bypass(s, channel, ZOIB_BYPASS);
        }
        if (!strcmp(a[1], "toggle")) {
            return zoib_panel_bypass(s, channel, ZOIB_TOGGLE);
        }
        return ZOIB_EINVAL;
    }
    if (n >= 2 && n <= 49 && !strcmp(a[0], "press")) {
        uint8_t keys[48];
        for (int i = 1; i < n; ++i) {
            if (!key(a[i], &keys[i - 1])) {
                return ZOIB_EINVAL;
            }
        }
        return zoib_panel_press(s, channel, keys, (size_t)(n - 1));
    }
    return ZOIB_EINVAL;
}

static zoib_result run(zoib_session *s, unsigned channel, enum group group, int n, char **a, const char **where)
{
    if (group == PING) {
        zoib_result rc = zoib_ping(s);
        if (rc == ZOIB_OK && puts("ok") < 0) {
            rc = ZOIB_EIO;
        }
        return rc;
    }
    if (group == STATUS) {
        return status(s);
    }
    if (group == RESET) {
        *where = "reset";
        return zoib_reset(s);
    }
    if (group == INSTALL) {
        return install(s, n - 1, a + 1, where);
    }
    if (group == PANEL) {
        return panel(s, channel, n - 1, a + 1);
    }
    if (group == SD) {
        zoib_sd *sd = NULL;
        zoib_result rc = zoib_sd_create(s, &sd);
        if (rc == ZOIB_OK) {
            rc = files(sd, n - 1, a + 1, where);
        }
        zoib_sd_destroy(sd);
        return rc;
    }
    if (group == PATCH) {
        zoib_patch *patch = NULL;
        zoib_result rc = zoib_patch_create(s, &patch);
        if (rc == ZOIB_OK) {
            rc = patches(s, patch, n - 1, a + 1, where);
        }
        zoib_patch_destroy(patch);
        return rc;
    }
    return ZOIB_EINVAL;
}

static int exit_code(zoib_result rc)
{
    switch (rc) {
    case ZOIB_OK: return 0;
    case ZOIB_EINVAL: return 2;
    case ZOIB_ETIMEDOUT: return 3;
    case ZOIB_EINTEGRITY: return 5;
    case ZOIB_EBUSY:
    case ZOIB_ENOENT:
    case ZOIB_ENOTSUP:
    case ZOIB_ESTALE:
    case ZOIB_EMISSING:
    case ZOIB_EABI:
    case ZOIB_EPROVIDER:
    case ZOIB_EGUARD:
    case ZOIB_EREBOOT:
    case ZOIB_ERESIDENT:
    case ZOIB_ENOSERVICE:
    case ZOIB_EVERSION:
    case ZOIB_EEXIST:
    case ZOIB_ENOTREADY:
    case ZOIB_ELIMIT:
    case ZOIB_EQUARANTINED:
    case ZOIB_ETICKET:
    case ZOIB_EMODULE:
    case ZOIB_EOPTIONS:
    case ZOIB_EWIRING:
    case ZOIB_ECAPTURE:
    case ZOIB_ERESTORED:
    case ZOIB_ELOST:
    case ZOIB_ESUPERSEDED:
    case ZOIB_ECONFLICT:
    case ZOIB_EREVISION:
    case ZOIB_EPLACEMENT:
    case ZOIB_ECONNECTED:
    case ZOIB_EEDIT:
        return 4;
    default: return 1;
    }
}

int main(int argc, char **argv)
{
    platform_init();
    const char *device = getenv("ZOIB_DEV");
    int channel = 1, attempts = 5, timeout = 500;
    struct stream stream = {0};
    int n = argc - 1;
    char **a = argv + 1;
    while (n && a[0][0] == '-' && strcmp(a[0], "-h") && strcmp(a[0], "--help") && strcmp(a[0], "--help-all")) {
        char *opt = *a++;
        --n;
        if (!strcmp(opt, "--")) {
            break;
        }
        if (!strcmp(opt, "-v") || !strcmp(opt, "--verbose")) {
            stream.verbose = 1;
            continue;
        }
        char *value = strchr(opt, '=');
        if (value) {
            *value++ = 0;
        }
        if (strcmp(opt, "--dev") && strcmp(opt, "--channel") && strcmp(opt, "--tries") && strcmp(opt, "--timeout")) {
            fprintf(stderr, "error: unknown option: %s\n", opt);
            return 2;
        }
        if (!value && n) {
            value = *a++;
            --n;
        }
        if (!value || !*value) {
            fprintf(stderr, "error: missing value for %s\n", opt);
            return 2;
        }
        int valid = 1;
        if (!strcmp(opt, "--dev")) {
            device = value;
        } else if (!strcmp(opt, "--channel")) {
            valid = number(value, 1, 16, &channel);
        } else if (!strcmp(opt, "--tries")) {
            valid = number(value, 1, 1000, &attempts);
        } else {
            char *end;
            double ms = strtod(value, &end) * 1000;
            valid = !*end && ms >= 1 && ms <= 60000;
            if (valid) {
                timeout = (int)ms;
            }
        }
        if (!valid) {
            fprintf(stderr, "error: invalid %s: %s\n", opt, value);
            return 2;
        }
    }
    const struct command *cmd;
    int resolved = resolve(n, a, &cmd);
    if (!cmd) {
        if (resolved) {
            return resolved;
        }
        zoib_result output = flush_output();
        if (output != ZOIB_OK) {
            diagnose("stdout", output);
        }
        return exit_code(output);
    }
    if (cmd->group == LIVE) {
        return live(n - 1, a + 1);
    }
    if (cmd->group == NAM) {
        struct zoib_blob src;
        if (load(a[2], NAM_INPUT_LIMIT, &src) != ZOIB_OK) return 1;
        struct nam_output out;
        const char *why = nam_compile(src.bytes, src.size, local_name(a[3]), &out);
        free((void *)src.bytes);
        if (why) {
            fprintf(stderr, "nam: %s\n", why);
            return 1;
        }
        if (save(a[3], out.bytes, sizeof out.bytes, 1) != ZOIB_OK) return 1;
        printf("%s: %zu bytes, A2-Lite 48 kHz, probe SNR %.1f dB, %u internal clips\n",
               a[3], sizeof out.bytes, out.snr, out.clips);
        return exit_code(flush_output());
    }
    if (cmd->group == MIDI) {
        const char *backend = n == 3 ? a[2] : MIDI_DEFAULT;
        zoib_result rc = midi_list(backend);
        if (rc != ZOIB_OK) {
            diagnose(backend, rc);
            return 1;
        }
        rc = flush_output();
        if (rc != ZOIB_OK) {
            diagnose("stdout", rc);
        }
        return exit_code(rc);
    }
    const char *port = device && *device ? device : "MIDI";
    struct zoib_io io;
    zoib_result rc = stream_open(&stream, device, &io);
    if (rc != ZOIB_OK) {
        diagnose(port, rc);
        return 1;
    }
    zoib_session *s = NULL;
    const char *where = "error";
    rc = zoib_create(&io, (unsigned)timeout, (unsigned)attempts, &s);
    if (rc == ZOIB_OK) {
        rc = run(s, (unsigned)channel, cmd->group, n, a, &where);
    }
    if (rc != ZOIB_OK && where) {
        diagnose(where, rc);
    }
    zoib_destroy(s);
    zoib_result output = flush_output();
    if (rc == ZOIB_OK && output != ZOIB_OK) {
        diagnose("stdout", output);
        rc = output;
    }
    if (stream.midi.close) {
        zoib_result closed = stream_close(&stream);
        if (closed != ZOIB_OK) {
            diagnose(port, closed);
            if (rc == ZOIB_OK) {
                rc = closed;
            }
        }
    }
    return exit_code(rc);
}
