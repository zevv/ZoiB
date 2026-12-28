/* One owner for stdin, the MIDI session and the published patch view. */
#include "graph.h"
#include "stream.h"
#ifdef ZOIB_JACK
#include "capture/capture.h"
#endif
#include "input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void print_label(const char *s)
{
    putchar('"');
    for (; *s; ++s) {
        unsigned char c = *s;
        if (c < 32 || c == 127) {
            printf("\\x%02x", c);
        } else {
            if (c == '"' || c == '\\') {
                putchar('\\');
            }
            putchar(c);
        }
    }
    putchar('"');
}

static void print_port(struct zoib_port p)
{
    printf("%u:%u:%u", p.page, p.key, p.jack);
}

static void print_address(struct zoib_address a)
{
    print_port(a.first);
    if (a.cable) {
        putchar('/');
        print_port(a.second);
    }
}

void print_parameter(const struct zoib_parameter *p)
{
    printf("value ");
    print_address(p->address);
    printf(" %u ", p->value);
    if (p->address.cable) {
        printf("%+.2fdB", ((int)p->value - 10000) / 100.0);
    } else {
        print_label(p->display.text);
    }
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

static void print_module(const struct topology *g, const struct zoib_node *m)
{
    printf("module @%u %u:%u %u ", m->id, m->page, m->key, (unsigned)m->code);
    print_label(m->name.text);
    printf(" color %u options", m->color);
    for (unsigned j = 0; j < ZOIB_OPTIONS; ++j) {
        printf(" %u", m->options[j]);
    }
    putchar('\n');
    for (size_t j = 0; j < g->ports; ++j) {
        const struct zoib_jack *p = g->jacks + j;
        if (p->port.page != m->page || p->port.key != m->key) {
            continue;
        }
        printf("port ");
        print_port(p->port);
        printf(" @%u:%u %s %s ", m->id, p->port.jack, p->audio ? "audio" : "cv", p->input ? "in" : "out");
        print_label(p->name.text);
        putchar('\n');
    }
}

static void print_focus(const struct zoib_observation *o)
{
    printf("focus slot %u page %u ", o->slot, o->page);
    if (o->selected) {
        print_port(o->focus);
    } else {
        printf("grid");
    }
    putchar('\n');
}

void print_snapshot(const struct editor *e)
{
    printf("begin snapshot %u\n", e->graph.revision);
    print_focus(&e->observed);
    for (size_t i = 0; i < e->graph.count; ++i) {
        print_module(&e->graph, e->graph.nodes + i);
    }
    for (size_t i = 0; i < e->params.count; ++i) {
        print_parameter(e->params.items + i);
    }
    puts("end");
}

static const struct zoib_node *node(const struct topology *g, unsigned id)
{
    for (size_t i = 0; i < g->count; ++i) {
        if (g->nodes[i].id == id) {
            return g->nodes + i;
        }
    }
    return NULL;
}

static void modules(const struct topology *old, const struct topology *now)
{
    for (size_t i = 0; i < old->count; ++i) {
        if (!node(now, old->nodes[i].id)) {
            printf("remove module @%u\n", old->nodes[i].id);
        }
    }
    for (size_t i = 0; i < now->count; ++i) {
        const struct zoib_node *m = now->nodes + i, *prev = node(old, m->id);
        if (!prev || prev->page != m->page || prev->key != m->key || prev->color != m->color ||
            prev->code != m->code || strcmp(prev->name.text, m->name.text) ||
            memcmp(prev->options, m->options, sizeof m->options)) {
            print_module(now, m);
        }
    }
}

/* The control library delivers parameters sorted by source, kind and target. */
static int order(const struct zoib_address *a, const struct zoib_address *b)
{
    int n = memcmp(&a->first, &b->first, sizeof a->first);
    if (n) {
        return n;
    }
    if (a->cable != b->cable) {
        return a->cable - b->cable;
    }
    return memcmp(&a->second, &b->second, sizeof a->second);
}

static int values(const struct parameters *old, const struct parameters *now, int emit)
{
    size_t i = 0, j = 0;
    while (i < old->count || j < now->count) {
        const struct zoib_parameter *a = i < old->count ? old->items + i : NULL;
        const struct zoib_parameter *b = j < now->count ? now->items + j : NULL;
        int cmp = !a ? 1 : !b ? -1 : order(&a->address, &b->address);
        /* Some stock formatters read modulated DSP state. It is not a knob
         * edit. Read/show still include the most recent formatted text. */
        if (cmp || a->value != b->value ||
            strcmp(a->module.text, b->module.text) || strcmp(a->jack.text, b->jack.text) ||
            strcmp(a->target_module.text, b->target_module.text) || strcmp(a->target_jack.text, b->target_jack.text)) {
            if (!emit) {
                return 1;
            }
            if (cmp < 0) {
                printf("remove value ");
                print_address(a->address);
                putchar('\n');
            } else {
                print_parameter(b);
            }
        }
        if (cmp <= 0) {
            ++i;
        }
        if (cmp >= 0) {
            ++j;
        }
    }
    return 0;
}

static zoib_result copy_graph(void *ctx, const struct zoib_graph *g)
{
    struct topology *t = ctx;
    if ((g->node_count && !g->nodes) || g->node_count > SIZE_MAX / sizeof *t->nodes ||
        (g->jack_count && !g->jacks) || g->jack_count > SIZE_MAX / sizeof *t->jacks) {
        return ZOIB_EBADMSG;
    }
    if (g->node_count) {
        t->nodes = malloc(g->node_count * sizeof *t->nodes);
        if (!t->nodes) {
            return ZOIB_ENOMEM;
        }
        memcpy(t->nodes, g->nodes, g->node_count * sizeof *t->nodes);
    }
    if (g->jack_count) {
        t->jacks = malloc(g->jack_count * sizeof *t->jacks);
        if (!t->jacks) {
            return ZOIB_ENOMEM;
        }
        memcpy(t->jacks, g->jacks, g->jack_count * sizeof *t->jacks);
    }
    t->count = g->node_count;
    t->ports = g->jack_count;
    t->revision = g->revision;
    return ZOIB_OK;
}

static zoib_result collect(void *ctx, const struct zoib_parameter *p)
{
    struct parameters *v = ctx;
    if (v->count == v->capacity) {
        if (v->capacity > SIZE_MAX / sizeof *v->items / 2) {
            return ZOIB_ENOMEM;
        }
        size_t cap = v->capacity ? 2 * v->capacity : 16;
        struct zoib_parameter *items = realloc(v->items, cap * sizeof *items);
        if (!items) {
            return ZOIB_ENOMEM;
        }
        v->items = items;
        v->capacity = cap;
    }
    v->items[v->count++] = *p;
    return ZOIB_OK;
}

static void release(struct topology *g)
{
    free(g->nodes);
    free(g->jacks);
}

/* Publish only complete snapshots from the same structural revision. Value
 * changes during transfer are picked up by the next probe, not overwritten. */
static zoib_result observe(struct editor *e, int force)
{
    struct zoib_observation o = {0}, check = {0};
    zoib_result rc = zoib_patch_observe(e->patch, &o);
    if (rc != ZOIB_OK) {
        return rc;
    }
    int initial = !e->graph.revision || e->busy;
    int graph = initial || o.revision != e->graph.revision;
    int params = graph || force || e->resample || o.values != e->observed.values;
    int focus = o.slot != e->observed.slot || o.page != e->observed.page ||
        o.selected != e->observed.selected || memcmp(&o.focus, &e->observed.focus, sizeof o.focus);
    struct topology next = {0};
    struct parameters v = {0};
    if (graph) {
        rc = zoib_patch_graph(e->patch, copy_graph, &next);
    }
    if (rc == ZOIB_OK && params) {
        rc = zoib_patch_params(e->patch, collect, &v);
    }
    if (rc == ZOIB_OK && params) {
        rc = zoib_patch_observe(e->patch, &check);
    }
    if (rc != ZOIB_OK) {
        goto done;
    }
    if (params && (o.revision != check.revision || (graph && o.revision != next.revision))) {
        e->busy = 1;
        puts("busy graph changed during observation");
        goto done;
    }
    if (!initial && (graph || focus || (params && values(&e->params, &v, 0)))) {
        printf("begin change %u\n", o.revision);
        if (focus) {
            print_focus(&o);
        }
        if (graph) {
            modules(&e->graph, &next);
        }
        if (params) {
            values(&e->params, &v, 1);
        }
        puts("end");
    }
    if (graph) {
        release(&e->graph);
        e->graph = next;
        next = (struct topology){0};
    }
    if (params) {
        free(e->params.items);
        e->params = v;
        v.items = NULL;
    }
    /* PARAMS can have sampled either side of a concurrent turn. Recheck even
     * if the user turns back to the starting value before the next tick. */
    e->resample = params && o.values != check.values;
    /* Don't lose a peak sampled at the other end of a download. */
    if (check.dsp_tenths > o.dsp_tenths) {
        o.dsp_tenths = check.dsp_tenths;
        o.dsp_source = check.dsp_source;
    }
    e->observed = o;
    e->busy = 0;
    if (initial) {
        print_snapshot(e);
    }
done:
    release(&next);
    free(v.items);
    return rc;
}

static zoib_result millis(int64_t *out)
{
    uint64_t now;
    zoib_result rv = now_ms(&now);
    if (rv != ZOIB_OK) {
        return rv;
    }
    if (now > INT64_MAX) {
        return ZOIB_EIO;
    }
    *out = (int64_t)now;
    return ZOIB_OK;
}

/* Telemetry is independent of graph changes. Sync always gets a reading. */
static zoib_result report_dsp(struct editor *e, int force)
{
    int64_t now;
    zoib_result rc = millis(&now);
    if (rc != ZOIB_OK || !dsp_update(&e->meter, &e->observed, now, force)) {
        return rc;
    }
    struct dsp_reading r = e->meter.reported;
    if (!r.source) {
        puts("dsp unavailable");
        return ZOIB_OK;
    }
    printf("dsp %u.%u%% %s", r.tenths / 10, r.tenths % 10, r.source == ZOIB_DSP_BLOCK ? "block" : "meter");
    if (r.peak > r.tenths) {
        printf(" peak %u.%u%%", r.peak / 10, r.peak % 10);
    }
    putchar('\n');
    return ZOIB_OK;
}

static zoib_result flush_output(zoib_result rc)
{
    int failed = fflush(stdout) || ferror(stdout);
    return rc != ZOIB_OK ? rc : failed ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result refresh(struct editor *e, int force, int sync)
{
    int initial = !e->graph.revision || e->busy;
    zoib_result rc = observe(e, force);
    if (rc == ZOIB_EBUSY) {
        if (!e->busy) {
            puts("busy waiting for stable patch");
        }
        e->busy = 1;
        rc = ZOIB_OK;
    }
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (e->busy) {
        e->meter = (struct dsp_meter){0};
    } else {
        rc = report_dsp(e, initial || sync);
    }
    /* Observe the display even while the patch graph is busy. */
    if (rc == ZOIB_OK) {
        zoib_result screen = display_poll(&e->watch);
        if (screen != ZOIB_OK) {
            fprintf(stderr, "display: %s (%u)\n", zoib_strerror(screen), (unsigned)screen);
        }
    }
    return flush_output(rc);
}

/* Split in place. No shell expansion, comments or command chaining. */
static zoib_result split(char *line, char **args, unsigned max, unsigned *out)
{
    char *dst = line;
    unsigned n = 0;
    while (*line) {
        line += strspn(line, " \t\r");
        if (!*line) {
            break;
        }
        if (n == max) {
            return ZOIB_EINVAL;
        }
        args[n++] = dst;
        char quote = 0;
        while (*line) {
            char c = *line++;
            if (!quote && (c == ' ' || c == '\t' || c == '\r')) {
                break;
            }
            if (c == '\\') {
                if (!*line) {
                    return ZOIB_EINVAL;
                }
                *dst++ = *line++;
            } else if (c == quote) {
                quote = 0;
            } else if (!quote && (c == '"' || c == '\'')) {
                quote = c;
            } else {
                *dst++ = c;
            }
        }
        if (quote) {
            return ZOIB_EINVAL;
        }
        *dst++ = 0;
    }
    *out = n;
    return ZOIB_OK;
}

/* Definite refusals leave the editor available; transport, invalid replies
 * and unknown outcomes terminate the session rather than repeating an edit. */
static int line_refusal(zoib_result rc)
{
    switch (rc) {
    case ZOIB_EINVAL:
    case ZOIB_EBUSY:
    case ZOIB_ENOENT:
    case ZOIB_ENOTSUP:
    case ZOIB_ESTALE:
    case ZOIB_EEXIST:
    case ZOIB_ELIMIT:
    case ZOIB_EMODULE:
    case ZOIB_EOPTIONS:
    case ZOIB_EWIRING:
    case ZOIB_ECAPTURE:
    case ZOIB_ERESTORED:
    case ZOIB_ESUPERSEDED:
    case ZOIB_ECONFLICT:
    case ZOIB_EREVISION:
    case ZOIB_EPLACEMENT:
    case ZOIB_ECONNECTED:
    case ZOIB_EEDIT:
        return 1;
    default:
        return 0;
    }
}

static zoib_result loop(struct editor *e)
{
    char line[1024], input[INPUT_SIZE];
    unsigned used = 0, sequence = 0;
    int bad = 0;
    const int interval = 100;
    zoib_result rc = refresh(e, 0, 0);
    int64_t start;
    if (rc == ZOIB_OK) {
        rc = millis(&start);
    }
    while (rc == ZOIB_OK) {
        int64_t now;
        rc = millis(&now);
        if (rc != ZOIB_OK || now < start) {
            return ZOIB_EIO;
        }
        int64_t elapsed = now - start;
        unsigned size;
        rc = elapsed < interval ? input_read(input, (unsigned)(interval - elapsed), &size) : ZOIB_ETIMEDOUT;
        if (rc == ZOIB_ETIMEDOUT) {
            rc = refresh(e, 0, 0);
            if (rc == ZOIB_OK) {
                rc = millis(&start);
            }
            continue;
        }
        if (rc != ZOIB_OK) {
            return rc;
        }
        if (!size) {
            if (used || bad) {
                printf("error %u incomplete line at EOF\n", sequence + 1);
            }
            return flush_output(ZOIB_OK);
        }
        for (unsigned i = 0; i < size; ++i) {
            if (input[i] != '\n') {
                if (!input[i] || used == sizeof line - 1) {
                    bad = 1;
                } else {
                    line[used++] = input[i];
                }
                continue;
            }
            ++sequence;
            line[used] = 0;
            char *args[16];
            unsigned n;
            rc = bad ? ZOIB_EINVAL : split(line, args, sizeof args / sizeof args[0], &n);
            used = bad = 0;
            const char *problem = NULL;
            int query = 0;
            if (rc == ZOIB_OK) {
                if (!n) {
                    continue;
                }
                if (n == 1 && !strcmp(args[0], "quit")) {
                    return ZOIB_OK;
                }
                int force = !strcmp(args[0], "show") || !strcmp(args[0], "read");
                int sync = !strcmp(args[0], "sync");
                query = force || sync || !strcmp(args[0], "grid") ||
                        !strcmp(args[0], "flow") || !strcmp(args[0], "cv");
                if (query) {
                    rc = refresh(e, force, sync);
                    if (rc != ZOIB_OK) {
                        return rc;
                    }
                }
                rc = patch_command(e, (int)n, args, &problem);
            } else if (rc == ZOIB_EINVAL) {
                problem = "invalid line (quoting, length or argument count)";
            }
            if (problem && (rc == ZOIB_EINVAL || rc == ZOIB_EIO)) {
                printf("error %u %s\n", sequence, problem);
                rc = ZOIB_OK;
            } else if (line_refusal(rc)) {
                printf("error %u %s (%u)\n", sequence, zoib_strerror(rc), (unsigned)rc);
                rc = ZOIB_OK;
            }
            rc = flush_output(rc);
            if (rc == ZOIB_OK && !query) {
                rc = refresh(e, 0, 0);
            }
            if (rc == ZOIB_OK) {
                rc = millis(&start);
            }
            if (rc != ZOIB_OK) {
                return rc;
            }
        }
    }
    return rc;
}

zoib_result patch_session(zoib_patch *patch, zoib_session *session)
{
    struct editor e = { .patch = patch };
    zoib_result rc = zoib_patch_features(patch, &e.features);
    if (rc == ZOIB_OK) {
        zoib_result screen = zoib_display_create(session, &e.watch.display);
        if (screen != ZOIB_OK)
            fprintf(stderr, "display: %s (%u)\n", zoib_strerror(screen), (unsigned)screen);
        rc = loop(&e);
        zoib_display_destroy(e.watch.display);
    }
#ifdef ZOIB_JACK
    if (zoib_capture_stop(e.capture)) {
        perror("audio stop");
        if (rc == ZOIB_OK) {
            rc = ZOIB_EIO;
        }
    }
#endif
    release(&e.graph);
    free(e.params.items);
    free(e.types);
    return rc;
}
