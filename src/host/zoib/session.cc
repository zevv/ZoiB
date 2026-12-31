/* One owner for stdin, the MIDI session and the published patch view. */
#include "editor.hh"
#include "stream.h"
#include "input.h"
#include <stdio.h>
#include <string.h>

void print_label(const char *s)
{
    putchar('"');
    for (; *s; ++s) {
        unsigned char c = *s;
        if (c < 32 || c == 127) {
            printf("\\x%02x", c);
        } else {
            if (c == '"' || c == '\\') putchar('\\');
            putchar(c);
        }
    }
    putchar('"');
}

static void print_port(zoib_port p)
{
    printf("%u:%u:%u", p.page, p.key, p.jack);
}

static void print_address(zoib_address a)
{
    print_port(a.first);
    if (a.cable) {
        putchar('/');
        print_port(a.second);
    }
}

void print_parameter(const zoib_parameter *p)
{
    printf("value ");
    print_address(p->address);
    printf(" %u ", p->value);
    if (p->address.cable) printf("%+.2fdB", ((int)p->value - 10000) / 100.0);
    else print_label(p->display.text);
    putchar(' ');
    print_label(p->module.text);
    putchar(' ');
    print_label(p->jack.text);
    if (p->address.cable) {
        printf(" -> ");
        print_label(p->target_module.text);
        putchar(' ');
        print_label(p->target_jack.text);
    }
    putchar('\n');
}

static void print_module(const zoibpatch_module &module)
{
    auto &m = module.node;
    printf("module @%u %u:%u %u ", m.id, m.page, m.key, (unsigned)m.code);
    print_label(m.name.text);
    printf(" color %u options", m.color);
    for (auto v : m.options) printf(" %u", v);
    putchar('\n');
    for (auto &j : std::span(module.jacks, module.jack_count)) {
        printf("port ");
        print_port(j.port);
        printf(" @%u:%u %s %s ", m.id, j.port.jack, j.audio ? "audio" : "cv", j.input ? "in" : "out");
        print_label(j.name.text);
        putchar('\n');
    }
}

static void print_focus(const zoib_observation &o)
{
    printf("focus slot %u page %u ", o.slot, o.page);
    if (o.selected) print_port(o.focus);
    else printf("grid");
    putchar('\n');
}

void print_snapshot(const editor *e)
{
    printf("begin snapshot %u\n", e->view->observed.revision);
    print_focus(e->view->observed);
    for (auto &m : e->modules()) print_module(m);
    for (auto &p : e->params()) print_parameter(&p);
    puts("end");
}

static void print_changes(const zoib_observation &o, const zoibpatch_changes &d)
{
    printf("begin change %u\n", o.revision);
    if (d.focus) print_focus(o);
    for (auto id : std::span(d.removed_modules, d.removed_module_count)) printf("remove module @%u\n", id);
    for (auto *m : std::span(d.modules, d.module_count)) print_module(*m);
    for (auto &change : std::span(d.params, d.param_count)) {
        if (change.value) print_parameter(change.value);
        else {
            printf("remove value ");
            print_address(change.address);
            putchar('\n');
        }
    }
    puts("end");
}

static zoib_result millis(int64_t *out)
{
    uint64_t now;
    if (auto rc = now_ms(&now)) return rc;
    if (now > INT64_MAX) return ZOIB_EIO;
    *out = (int64_t)now;
    return ZOIB_OK;
}

/* Telemetry is independent of graph changes. Sync always gets a reading. */
static zoib_result report_dsp(editor *e, bool force)
{
    int64_t now;
    if (auto rc = millis(&now)) return rc;
    if (!dsp_update(&e->meter, &e->view->observed, now, force)) return ZOIB_OK;
    auto r = e->meter.reported;
    if (!r.source) {
        puts("dsp unavailable");
        return ZOIB_OK;
    }
    printf("dsp %u.%u%% %s", r.tenths / 10, r.tenths % 10, r.source == ZOIB_DSP_BLOCK ? "block" : "meter");
    if (r.peak > r.tenths) printf(" peak %u.%u%%", r.peak / 10, r.peak % 10);
    putchar('\n');
    return ZOIB_OK;
}

static zoib_result flush_output(zoib_result rc)
{
    int failed = fflush(stdout) || ferror(stdout);
    return rc != ZOIB_OK ? rc : failed ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result refresh(editor *e, bool force, bool sync)
{
    uint32_t previous = e->view ? e->view->observed.revision : 0;
    zoibpatch_changes d;
    e->view = nullptr;
    auto rc = zoibpatch_poll(e->model, force ? ZOIBPATCH_REFRESH_VALUES : ZOIBPATCH_POLL, &e->view, &d);
    if (rc == ZOIB_EBUSY || rc == ZOIB_EREVISION) {
        if (rc == ZOIB_EREVISION) puts("busy graph changed during observation");
        else if (!e->busy) puts("busy waiting for stable patch");
        e->busy = true;
        e->meter = {};
    } else {
        if (rc) return rc;
        e->busy = false;
        auto &o = e->view->observed;
        if (d.reset) print_snapshot(e);
        else if (previous != o.revision || d.focus || d.param_count) print_changes(o, d);
        if (auto failure = report_dsp(e, d.reset || sync)) return flush_output(failure);
    }
    // Observe the display even while the patch graph is busy.
    if (auto screen = display_poll(&e->watch))
        fprintf(stderr, "display: %s (%u)\n", zoib_strerror(screen), (unsigned)screen);
    return flush_output(ZOIB_OK);
}

/* Split in place. No shell expansion, comments or command chaining. */
static zoib_result split(char *line, char **args, unsigned max, unsigned *out)
{
    char *dst = line;
    unsigned n = 0;
    while (*line) {
        line += strspn(line, " \t\r");
        if (!*line) break;
        if (n == max) return ZOIB_EINVAL;
        args[n++] = dst;
        char quote = 0;
        while (*line) {
            char c = *line++;
            if (!quote && (c == ' ' || c == '\t' || c == '\r')) break;
            if (c == '\\') {
                if (!*line) return ZOIB_EINVAL;
                *dst++ = *line++;
            } else if (c == quote) {
                quote = 0;
            } else if (!quote && (c == '"' || c == '\'')) {
                quote = c;
            } else {
                *dst++ = c;
            }
        }
        if (quote) return ZOIB_EINVAL;
        *dst++ = 0;
    }
    *out = n;
    return ZOIB_OK;
}

/* Definite refusals leave the editor available; transport, invalid replies
 * and unknown outcomes terminate the session rather than repeating an edit. */
static bool line_refusal(zoib_result rc)
{
    switch (rc) {
    case ZOIB_EINVAL: case ZOIB_EBUSY: case ZOIB_ENOENT: case ZOIB_ENOTSUP:
    case ZOIB_ESTALE: case ZOIB_EEXIST: case ZOIB_ELIMIT: case ZOIB_EMODULE:
    case ZOIB_EOPTIONS: case ZOIB_EWIRING: case ZOIB_ECAPTURE: case ZOIB_ERESTORED:
    case ZOIB_ESUPERSEDED: case ZOIB_ECONFLICT: case ZOIB_EREVISION:
    case ZOIB_EPLACEMENT: case ZOIB_ECONNECTED: case ZOIB_EEDIT:
        return true;
    default: return false;
    }
}

static zoib_result loop(editor *e)
{
    char line[1024], input[INPUT_SIZE];
    unsigned used = 0, sequence = 0;
    bool bad = false;
    constexpr int interval = 100;
    if (auto rc = refresh(e, false, false)) return rc;
    int64_t start;
    if (auto rc = millis(&start)) return rc;
    for (;;) {
        int64_t now;
        if (millis(&now) != ZOIB_OK || now < start) return ZOIB_EIO;
        int64_t elapsed = now - start;
        unsigned size;
        auto rc = elapsed < interval ? input_read(input, (unsigned)(interval - elapsed), &size) : ZOIB_ETIMEDOUT;
        if (rc == ZOIB_ETIMEDOUT) {
            if ((rc = refresh(e, false, false))) return rc;
            if ((rc = millis(&start))) return rc;
            continue;
        }
        if (rc) return rc;
        if (!size) {
            if (used || bad) printf("error %u incomplete line at EOF\n", sequence + 1);
            return flush_output(ZOIB_OK);
        }
        for (unsigned i = 0; i < size; ++i) {
            if (input[i] != '\n') {
                if (!input[i] || used == sizeof line - 1) bad = true;
                else line[used++] = input[i];
                continue;
            }
            ++sequence;
            line[used] = 0;
            char *args[16];
            unsigned n;
            rc = bad ? ZOIB_EINVAL : split(line, args, std::size(args), &n);
            used = 0;
            bad = false;
            const char *problem = nullptr;
            bool query = false;
            if (rc == ZOIB_OK) {
                if (!n) continue;
                if (n == 1 && !strcmp(args[0], "quit")) return ZOIB_OK;
                bool force = !strcmp(args[0], "show") || !strcmp(args[0], "read");
                bool sync = !strcmp(args[0], "sync");
                query = force || sync || !strcmp(args[0], "grid") || !strcmp(args[0], "flow") || !strcmp(args[0], "cv");
                if (query && (rc = refresh(e, force, sync))) return rc;
                rc = patch_command(e, (int)n, args, &problem);
            } else {
                problem = "invalid line (quoting, length or argument count)";
            }
            if (problem && (rc == ZOIB_EINVAL || rc == ZOIB_EIO)) {
                printf("error %u %s\n", sequence, problem);
                rc = ZOIB_OK;
            } else if (line_refusal(rc)) {
                printf("error %u %s (%u)\n", sequence, zoib_strerror(rc), (unsigned)rc);
                rc = ZOIB_OK;
            }
            if ((rc = flush_output(rc))) return rc;
            if (!query && (rc = refresh(e, false, false))) return rc;
            if ((rc = millis(&start))) return rc;
        }
    }
}

zoib_result patch_session(zoib_patch *patch, zoib_session *session)
{
    editor e{.patch = patch};
    if (auto rc = zoib_patch_features(patch, &e.features)) return rc;
    if (auto rc = zoibpatch_create(patch, &e.model)) return rc;
    if (auto screen = zoib_display_create(session, &e.watch.display))
        fprintf(stderr, "display: %s (%u)\n", zoib_strerror(screen), (unsigned)screen);
    auto rc = loop(&e);
    zoib_display_destroy(e.watch.display);
    zoibpatch_destroy(e.model);
#ifdef ZOIB_JACK
    if (zoib_capture_stop(e.capture)) {
        perror("audio stop");
        if (rc == ZOIB_OK) rc = ZOIB_EIO;
    }
#endif
    return rc;
}
