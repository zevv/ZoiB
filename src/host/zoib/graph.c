/* Line commands resolve against the last published observation. Never rebase an edit. */
#include "catalog.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *decimal(const char *p, uint32_t limit, uint32_t *value)
{
    uint32_t n = 0;
    if (*p < '0' || *p > '9') {
        return NULL;
    }
    do {
        unsigned digit = *p++ - '0';
        if (digit > limit || n > (limit - digit) / 10) {
            return NULL;
        }
        n = n * 10 + digit;
    } while (*p >= '0' && *p <= '9');
    *value = n;
    return p;
}

int patch_number(const char *s, uint32_t max, uint32_t *n)
{
    const char *end = decimal(s, max, n);
    return end && !*end;
}

static int gain(const char *s, uint32_t *value)
{
    int negative = *s == '-';
    if (negative || *s == '+') {
        ++s;
    }
    uint32_t whole;
    const char *end = decimal(s, 100, &whole);
    if (!end) {
        return 0;
    }
    int cents = whole * 100;
    if (*end == '.') {
        ++end;
        if (*end < '0' || *end > '9') {
            return 0;
        }
        cents += (*end++ - '0') * 10;
        if (*end >= '0' && *end <= '9') {
            cents += *end++ - '0';
        }
    }
    if (strcasecmp(end, "dB")) {
        return 0;
    }
    *value = negative ? 10000 - cents : 10000 + cents;
    return *value <= 11200;
}

/* Match the complete label, allowing hyphens for spaces. Never guess a prefix. */
static int named(const char *name, const char *s)
{
    while (*name && *s && ((*name == ' ' && *s == '-') || !strncasecmp(name, s, 1))) {
        ++name;
        ++s;
    }
    return !*name && !*s;
}

static int position(const char *s, struct zoib_port *pos, int destination)
{
    uint32_t page, key;
    const char *end = decimal(s, destination ? 63 : 127, &page);
    if (!end || *end != ':') {
        return 0;
    }
    if (destination && !strcmp(end + 1, "auto")) {
        key = 40;
    } else if (!patch_number(end + 1, destination ? 39 : 43, &key)) {
        return 0;
    }
    *pos = (struct zoib_port){page, key, 0};
    return 1;
}

static const struct zoib_node *module(const struct topology *g, const char *s, struct zoib_port *pos)
{
    uint32_t id = 0;
    if (*s == '@') {
        if (!patch_number(s + 1, UINT32_MAX, &id) || !id) {
            return NULL;
        }
    } else if (!position(s, pos, 0)) {
        return NULL;
    }
    for (size_t i = 0; i < g->count; ++i) {
        const struct zoib_node *m = g->nodes + i;
        if (id ? m->id == id : m->page == pos->page && m->key == pos->key) {
            *pos = (struct zoib_port){m->page, m->key, 0};
            return m;
        }
    }
    return NULL;
}

static int port(const struct topology *g, char *s, struct zoib_port *result)
{
    char *sep = *s == '@' ? strpbrk(s, ":.") : strrchr(s, ':');
    if (!sep) {
        return 0;
    }
    int label = *sep == '.';
    *sep++ = 0;
    uint32_t jack = 0;
    if (!module(g, s, result) || (!label && !patch_number(sep, 127, &jack))) {
        return 0;
    }
    unsigned matches = 0;
    for (size_t i = 0; i < g->ports; ++i) {
        const struct zoib_jack *j = g->jacks + i;
        if (j->port.page == result->page && j->port.key == result->key &&
            (label ? named(j->name.text, sep) : j->port.jack == jack)) {
            *result = j->port;
            ++matches;
        }
    }
    return matches == 1;
}

static const struct zoib_node *owner(const struct topology *g, struct zoib_port p)
{
    for (size_t i = 0; i < g->count; ++i) {
        if (g->nodes[i].page == p.page && g->nodes[i].key == p.key) {
            return g->nodes + i;
        }
    }
    return NULL;
}

static const struct zoib_jack *jack_at(const struct topology *g, struct zoib_port p)
{
    for (size_t i = 0; i < g->ports; ++i) {
        if (!memcmp(&g->jacks[i].port, &p, sizeof p)) {
            return g->jacks + i;
        }
    }
    return NULL;
}

static const struct zoib_parameter *parameter(const struct editor *e, char *s)
{
    struct zoib_address a = {0};
    char *slash = strchr(s, '/');
    if (slash) {
        *slash++ = 0;
        a.cable = 1;
        if (!port(&e->graph, slash, &a.second)) {
            return NULL;
        }
    }
    if (!port(&e->graph, s, &a.first)) {
        return NULL;
    }
    for (size_t i = 0; i < e->params.count; ++i) {
        if (!memcmp(&e->params.items[i].address, &a, sizeof a)) {
            return e->params.items + i;
        }
    }
    return NULL;
}

struct type_collection {
    struct zoib_type *items;
    size_t count, capacity;
};

static zoib_result collect_type(void *ctx, const struct zoib_type *type)
{
    struct type_collection *c = ctx;
    /* The SDK validates descriptors and uniqueness; bound storage by the code domain. */
    if (type->code >= TYPE_CODE_LIMIT || c->count >= TYPE_CODE_LIMIT) {
        return ZOIB_EBADMSG;
    }
    if (c->count == c->capacity) {
        size_t capacity = c->capacity ? 2 * c->capacity : 8;
        struct zoib_type *items = realloc(c->items, capacity * sizeof *items);
        if (!items) {
            return ZOIB_ENOMEM;
        }
        c->items = items;
        c->capacity = capacity;
    }
    c->items[c->count++] = *type;
    return ZOIB_OK;
}

static zoib_result catalog(struct editor *e)
{
    if (e->types_ready) {
        return ZOIB_OK;
    }
    struct type_collection c = {0};
    zoib_result rc = zoib_patch_types(e->patch, collect_type, &c);
    if (rc != ZOIB_OK) {
        free(c.items);
        return rc;
    }
    e->types = c.items;
    e->type_count = c.count;
    e->types_ready = 1;
    return ZOIB_OK;
}

static const struct zoib_type *type_by_code(const struct editor *e, uint16_t code)
{
    if (code < TYPE_CODE_LIMIT) {
        for (size_t i = 0; i < e->type_count; ++i) {
            if (e->types[i].code == code) {
                return e->types + i;
            }
        }
    }
    return NULL;
}

/* Resolve names in exactly one catalogue: pedal for commands, built-in for help. */
static uint16_t type_code(const struct editor *e, const char *name)
{
    uint32_t raw;
    if (*name && !name[strspn(name, "0123456789")]) {
        return patch_number(name, TYPE_CODE_LIMIT - 1, &raw) ? raw : TYPE_CODE_LIMIT;
    }
    uint16_t found = TYPE_CODE_LIMIT;
    size_t count = e ? e->type_count : TYPE_CODE_LIMIT;
    for (size_t i = 0; i < count; ++i) {
        const struct module_spec *s = e ? NULL : known_spec(i);
        const char *label = e ? e->types[i].name.text : s ? s->name : NULL;
        if (label && named(label, name)) {
            if (found != TYPE_CODE_LIMIT) {
                return TYPE_CODE_LIMIT;
            }
            found = e ? e->types[i].code : i;
        }
    }
    return found;
}

static const char *choice(const struct zoib_type *t, const struct module_spec *s, unsigned i, unsigned j)
{
    if (s) {
        return s->options[i].labels[j];
    }
    const struct zoib_option *o = t->options + i;
    return o->named ? o->choices[j].text : NULL;
}

/* Use a known layout offline or after module_spec() matched the live type.
 * Otherwise keep the pedal's own labels and numeric ranges. */
static void show_type(unsigned code, const struct module_spec *s, const struct zoib_type *t)
{
    printf("type %u ", code);
    print_label(s ? s->name : t->name.text);
    unsigned count = s ? s->count : t->count;
    for (unsigned i = 0; i < count; ++i) {
        unsigned values = s ? s->options[i].count : t->options[i].count;
        putchar(' ');
        print_label(s ? s->options[i].name : t->options[i].name.text);
        putchar('=');
        if (!values) {
            printf("fixed");
        } else if (!s && !t->options[i].named) {
            printf("0..%u", values - 1);
        } else {
            for (unsigned j = 0; j < values; ++j) {
                if (j) {
                    putchar('|');
                }
                print_label(choice(t, s, i, j));
            }
        }
    }
    putchar('\n');
}

static int palette(const struct zoib_type *t, const char *name, int insert, uint32_t *color)
{
    if (!strcasecmp(name, "auto")) {
        *color = class_color(t);
        return *color != 0;
    }
    if (patch_number(name, 15, color) && *color) {
        return 1;
    }
    for (unsigned i = insert ? 0 : 1; color_name(i); ++i) {
        if (!strcasecmp(name, color_name(i))) {
            *color = i;
            return 1;
        }
    }
    return 0;
}

static int setting(const struct zoib_type *t, const struct module_spec *s, struct zoib_edit *edit, char *arg)
{
    char *eq = strchr(arg, '=');
    if (!eq || eq == arg || !eq[1]) {
        return 0;
    }
    *eq++ = 0;
    unsigned count = s ? s->count : t->count;
    uint32_t index, value;
    int raw = patch_number(arg, 7, &index);
    if (!raw) {
        index = 8;
        for (unsigned i = 0; i < count; ++i) {
            if (named(s ? s->options[i].name : t->options[i].name.text, arg)) {
                if (index != 8) {
                    return 0;
                }
                index = i;
            }
        }
    }
    if (index >= count || (edit->mask & (1u << index))) {
        return 0;
    }
    unsigned values = s ? s->options[index].count : t->options[index].count;
    value = values;
    if (!raw) {
        for (unsigned j = 0; j < values; ++j) {
            const char *label = choice(t, s, index, j);
            if (label && (named(label, eq) || (*label == 'x' && !strcmp(eq, label + 1)))) {
                if (value != values) {
                    return 0;
                }
                value = j;
            }
        }
    }
    if (value == values && (!patch_number(eq, 255, &value) || value >= values)) {
        return 0;
    }
    edit->mask |= 1u << index;
    edit->options[index] = value;
    return 1;
}

zoib_result patch_guide(const struct editor *e, int n, char **args, const char **problem)
{
    const char *text = n ? patch_topic(args[0]) : NULL;
    const struct patch_verb *verb = n ? patch_verb(args[0]) : NULL;
    int commands = n && !strcmp(args[0], "commands");
    int list = n && !strcmp(args[0], "modules");
    const struct module_spec *s = NULL;
    struct zoib_edit edit = {0};
    if (text || verb || commands || list) {
        if (n != 1) {
            INVALID("expected one help topic");
        }
    } else if (n) {
        edit.code = type_code(NULL, args[0]);
        s = known_spec(edit.code);
        if (!s) {
            INVALID("unknown help topic or ambiguous type; use a code from help modules");
        }
        for (int i = 1; i < n; ++i) {
            if (!setting(NULL, s, &edit, args[i])) {
                INVALID("invalid or duplicate option");
            }
        }
    }
    if (e) {
        puts("begin help");
    }
    if (!n) {
        patch_help();
    } else if (text) {
        puts(text);
    } else if (commands) {
        patch_commands(1);
    } else if (verb) {
        printf("%s%s\n%s\n", verb->name, verb->args, verb->text);
    } else {
        puts("Built-in reference, not pedal inventory. Use types in the session to check availability.");
        if (list || edit.code < ZOIB_CUSTOM_TYPE) {
            puts("Stock modules: see the Empress ZOIA manual\n"
                 "https://empresseffects.com/cdn/shop/files/ZOIA_Manual_1_dot_13.pdf?v=7828243267531505869");
        }
        if (list) {
            puts("zoib help patch TYPE [OPTION=VALUE ...] or help TYPE in session. ZoiB types start at 256.");
            for (unsigned i = 0; i < TYPE_CODE_LIMIT; ++i) {
                const struct module_spec *item = known_spec(i);
                if (item) {
                    printf("type %u ", i);
                    print_label(item->name);
                    putchar('\n');
                }
            }
        } else {
            show_type(edit.code, s, NULL);
            preview(s, &edit, 1);
            if (s->help) {
                puts(s->help);
            }
        }
    }
    if (e) {
        if (!n) {
            printf("Pedal support: initial gain=%s cv=%s color=%s\n",
                   e->features & ZOIB_PATCH_STRENGTH ? "yes" : "no",
                   e->features & ZOIB_PATCH_CV ? "yes" : "no",
                   e->features & ZOIB_PATCH_COLOR ? "yes" : "no");
        }
        puts("end");
    }
    return ZOIB_OK;
}

static unsigned width(const struct topology *g, const struct zoib_node *m)
{
    unsigned n = 0;
    for (size_t i = 0; i < g->ports; ++i) {
        struct zoib_port p = g->jacks[i].port;
        if (p.page == m->page && p.key == m->key) {
            ++n;
        }
    }
    return n ? n : 1;
}

/* Match PATCH's packed row-major cells, not the sparse file jack indices.
 * Report imported overlaps rather than silently showing one occupant. */
static zoib_result layout(const struct topology *g, unsigned page, const struct zoib_node *skip, uint32_t cells[40])
{
    for (size_t i = 0; i < g->count; ++i) {
        const struct zoib_node *m = g->nodes + i;
        if (m == skip || m->page != page) {
            continue;
        }
        unsigned end = m->key + width(g, m);
        if (end > 40) {
            return ZOIB_EPLACEMENT;
        }
        for (unsigned k = m->key; k < end; ++k) {
            if (cells[k]) {
                return ZOIB_EPLACEMENT;
            }
            cells[k] = m->id;
        }
    }
    return ZOIB_OK;
}

static zoib_result place(const struct topology *g, struct zoib_port *pos, unsigned need, const struct zoib_node *skip)
{
    uint32_t cells[40] = {0};
    zoib_result rc = layout(g, pos->page, skip, cells);
    if (rc != ZOIB_OK) {
        return rc;
    }
    if (!need) {
        return ZOIB_EPLACEMENT;
    }
    unsigned free = 0;
    for (unsigned k = 0; k < 40; ++k) {
        free = cells[k] ? 0 : free + 1;
        if (free == need) {
            pos->key = k + 1 - need;
            return ZOIB_OK;
        }
    }
    return ZOIB_EPLACEMENT;
}

static void node_row(const struct zoib_node *m)
{
    printf("@%u %u:%u ", m->id, m->page, m->key);
    print_label(m->name.text);
    putchar('\n');
}

static void grid(const struct topology *g, unsigned page, const uint32_t cells[40])
{
    printf("begin grid %u %u\n", page, g->revision);
    for (unsigned k = 0; k < 40; ++k) {
        if (!(k % 8)) {
            printf("%2u:", k);
        }
        if (cells[k]) {
            char label[16];
            snprintf(label, sizeof label, "@%u", cells[k]);
            printf(" %4s", label);
        } else {
            printf("    .");
        }
        if (k % 8 == 7) {
            putchar('\n');
        }
    }
    for (size_t i = 0; i < g->count; ++i) {
        if (g->nodes[i].page == page) {
            node_row(g->nodes + i);
        }
    }
    puts("end");
}


/* One row per source jack; take strengths from the current parameter view,
 * not the graph download (gain changes do not advance the revision). */
static zoib_result flow(const struct editor *e)
{
    const struct topology *g = &e->graph;
    printf("begin flow %u\n", g->revision);
    for (size_t i = 0; i < g->count; ++i) {
        node_row(g->nodes + i);
    }
    const struct zoib_jack *last = NULL;
    for (size_t i = 0; i < e->params.count; ++i) {
        const struct zoib_parameter *p = e->params.items + i;
        if (!p->address.cable) {
            continue;
        }
        struct zoib_port a = p->address.first, b = p->address.second;
        const struct zoib_node *src = owner(g, a), *dst = owner(g, b);
        const struct zoib_jack *j = jack_at(g, a);
        if (!src || !dst || !j) {
            return ferror(stdout) ? ZOIB_EIO : ZOIB_EBADMSG;
        }
        if (last != j) {
            if (last) {
                putchar('\n');
            }
            printf("%s @%u:%u ->", j->audio ? "audio" : "cv", src->id, a.jack);
            last = j;
        }
        printf(" @%u:%u", dst->id, b.jack);
        if (p->value != 10000) {
            printf("(%+.2fdB)", ((int)p->value - 10000) / 100.0);
        }
    }
    if (last) {
        putchar('\n');
    }
    puts("end");
    return ZOIB_OK;
}

static zoib_result sample_cv(struct editor *e, int n, char **args, const char **problem)
{
    struct zoib_port pos;
    uint32_t count = 1;
    if ((n != 2 && n != 3) || (n == 3 && (!patch_number(args[2], 16, &count) || !count)) ||
        !port(&e->graph, args[1], &pos)) {
        INVALID("cv PORT [1..16]");
    }
    const struct zoib_jack *j = jack_at(&e->graph, pos);
    if (!j || j->audio) {
        INVALID("expected a CV input or output");
    }
    if (!(e->features & ZOIB_PATCH_CV)) {
        return ZOIB_ENOTSUP;
    }
    struct zoib_cv sample;
    int32_t low = INT32_MAX, high = INT32_MIN;
    for (uint32_t i = 0; i < count; ++i) {
        zoib_result rc = zoib_patch_cv(e->patch, &pos, e->graph.revision, &sample);
        if (rc != ZOIB_OK) {
            return rc;
        }
        if (sample.input != j->input) {
            return ZOIB_EBADMSG;
        }
        if (sample.signal < low) {
            low = sample.signal;
        }
        if (sample.signal > high) {
            high = sample.signal;
        }
    }
    const double scale = 2147483648.0;
    double signal = sample.signal / scale;
    printf("cv %u:%u:%u ", pos.page, pos.key, pos.jack);
    if (sample.input) {
        double base = sample.knob / 65536.0, sum = base + signal;
        printf("in base=%.5f incoming=%.5f sum01=%.5f", base, signal, sum < 0 ? 0 : sum > 1 ? 1 : sum);
    } else {
        printf("out signal=%.5f", signal);
    }
    if (count > 1) {
        printf(" samples=%u signal-min=%.5f signal-max=%.5f", count, low / scale, high / scale);
    }
    putchar('\n');
    return ZOIB_OK;
}

zoib_result patch_command(struct editor *e, int n, char **args, const char **problem)
{
    *problem = NULL;
    const char *cmd = args[0];
    if (!strcmp(cmd, "help")) {
        return patch_guide(e, n - 1, args + 1, problem);
    }
#ifdef ZOIB_JACK
    if (!strcmp(cmd, "audio")) {
        return audio_command(e, n, args, problem);
    }
#endif
    if (!strcmp(cmd, "sync")) {
        uint32_t token;
        if (n != 2 || !patch_number(args[1], UINT32_MAX, &token)) {
            INVALID("sync NUMBER");
        }
        printf("sync %u\n", token);
        return ZOIB_OK;
    }
    if (e->busy) {
        return ZOIB_EBUSY;
    }
    if (n == 1 && !strcmp(cmd, "flow")) {
        return flow(e);
    }
    if (!strcmp(cmd, "cv")) {
        return sample_cv(e, n, args, problem);
    }
    if (!strcmp(cmd, "grid")) {
        uint32_t page = e->observed.page, cells[40] = {0};
        if (n > 2 || (n == 2 && !patch_number(args[1], 63, &page))) {
            INVALID("grid PAGE (0..63)");
        }
        if (page > 63) {
            return ZOIB_EINVAL;
        }
        zoib_result rc = layout(&e->graph, page, NULL, cells);
        if (rc != ZOIB_OK) {
            return rc;
        }
        grid(&e->graph, page, cells);
        return ZOIB_OK;
    }
    if (n == 1 && !strcmp(cmd, "show")) {
        print_snapshot(e);
        return ZOIB_OK;
    }
    if (!strcmp(cmd, "types")) {
        zoib_result rc = catalog(e);
        if (rc != ZOIB_OK) {
            return rc;
        }
        struct zoib_port pos;
        const struct zoib_node *m = NULL;
        if (n > 1 && args[1][0] == '@' && !(m = module(&e->graph, args[1], &pos))) {
            INVALID("unknown module");
        }
        const struct zoib_type *one = NULL;
        if (n > 1) {
            one = type_by_code(e, m ? m->code : type_code(e, args[1]));
            if (!one) {
                if (m) {
                    return ZOIB_EMODULE;
                }
                INVALID("unknown or ambiguous type");
            }
        }
        const struct module_spec *s = one ? module_spec(one) : NULL;
        struct zoib_edit edit = { .code = one ? one->code : 0 };
        if (n > 2 && !s) {
            return ZOIB_ENOTSUP;
        }
        for (int i = 2; i < n; ++i) {
            if (!setting(one, s, &edit, args[i])) {
                INVALID("invalid or duplicate option");
            }
        }
        if (m && s) {
            for (unsigned i = 0; i < s->count; ++i) {
                if (edit.mask & (1u << i)) {
                    continue;
                }
                if (m->options[i] >= s->options[i].count) {
                    return ZOIB_EOPTIONS;
                }
                edit.options[i] = m->options[i];
                edit.mask |= 1u << i;
            }
        }
        puts("begin types");
        for (size_t i = 0; i < e->type_count; ++i) {
            if (!one || one == e->types + i) {
                const struct zoib_type *t = e->types + i;
                show_type(t->code, one ? s : module_spec(t), t);
            }
        }
        if (one && (e->features & ZOIB_PATCH_COLOR)) {
            unsigned color = m ? m->color : class_color(one);
            printf("color %u %s\n", color, color_name(color) ? color_name(color) : "unknown");
        }
        if (s) {
            preview(s, &edit, 1);
        } else if (one) {
            puts("layout unavailable");
        }
        puts("end");
        return ZOIB_OK;
    }
    if (!strcmp(cmd, "read") || !strcmp(cmd, "set")) {
        int read = !strcmp(cmd, "read");
        if (read ? n != 2 : n != 3 && (n != 5 || strcmp(args[3], "--if-value"))) {
            INVALID("read PARAM | set PARAM VALUE [--if-value OLD]");
        }
        const struct zoib_parameter *p = parameter(e, args[1]);
        if (!p) {
            INVALID("unknown or ambiguous knob/cable");
        }
        if (read) {
            print_parameter(p);
            return ZOIB_OK;
        }
        uint32_t max = p->address.cable ? 11200 : 65535, value, old = p->value;
        if (n == 5 && !patch_number(args[4], max, &old)) {
            INVALID("--if-value requires a raw integer");
        }
        if (!patch_number(args[2], max, &value)) {
            if (p->address.cable) {
                if (!gain(args[2], &value)) {
                    INVALID("expected 0..11200 or -100..+12dB");
                }
            } else {
                zoib_result rc = catalog(e);
                if (rc != ZOIB_OK) {
                    return rc;
                }
                if (!knob_value(e, p, args[2], &value)) {
                    INVALID("expected 0..65535, 0..1cv, 0..100% or jack units");
                }
            }
        }
        return zoib_patch_set_at(e->patch, &p->address, value, old, e->graph.revision);
    }

    static const char *const names[] = { "insert", "delete", "move", "configure", "connect", "disconnect" };
    int op = 0;
    while (op <= ZOIB_DISCONNECT && strcmp(names[op], cmd)) {
        ++op;
    }
    if (op > ZOIB_DISCONNECT) {
        INVALID("unknown command");
    }
    struct zoib_edit edit = { .revision = e->graph.revision, .operation = op };
    if (n >= 3 && !strcmp(args[n - 2], "--if-revision")) {
        uint32_t revision;
        if (!patch_number(args[n - 1], UINT32_MAX, &revision) || !revision) {
            INVALID("invalid revision");
        }
        if (revision != edit.revision) {
            return ZOIB_EREVISION;
        }
        n -= 2;
    }
    if (op == ZOIB_CONNECT || op == ZOIB_DISCONNECT) {
        if ((n != 3 && !(op == ZOIB_CONNECT && n == 4)) ||
            !port(&e->graph, args[1], &edit.first) || !port(&e->graph, args[2], &edit.second)) {
            INVALID("connect SOURCE TARGET [GAIN] | disconnect SOURCE TARGET");
        }
        if (n == 4) {
            uint32_t value;
            if (!patch_number(args[3], 11200, &value) && !gain(args[3], &value)) {
                INVALID("expected 0..11200 or -100..+12dB");
            }
            if (!(e->features & ZOIB_PATCH_STRENGTH)) {
                return ZOIB_ENOTSUP;
            }
            struct zoib_wire wire = { edit.first, edit.second, value };
            return zoib_patch_connect_at(e->patch, &wire, edit.revision);
        }
    } else {
        if (op == ZOIB_DELETE ? n != 2 : op == ZOIB_MOVE ? n != 3 : n < 3) {
            INVALID("wrong argument count");
        }
        const struct zoib_node *m = NULL;
        if (op == ZOIB_INSERT) {
            if (!position(args[1], &edit.first, 1)) {
                INVALID("invalid destination page:key");
            }
        } else {
            m = module(&e->graph, args[1], &edit.first);
            if (!m) {
                INVALID("unknown module");
            }
        }
        if (op == ZOIB_MOVE) {
            if (!position(args[2], &edit.second, 1)) {
                INVALID("invalid destination page:key");
            }
            if (edit.second.key == 40) {
                zoib_result rc = place(&e->graph, &edit.second, width(&e->graph, m), m);
                if (rc != ZOIB_OK) {
                    return rc;
                }
            }
        }
        if (op == ZOIB_INSERT || op == ZOIB_CONFIGURE) {
            zoib_result rc = catalog(e);
            if (rc != ZOIB_OK) {
                return rc;
            }
            int insert = op == ZOIB_INSERT, colored = 0;
            const struct zoib_type *t = type_by_code(e, insert ? type_code(e, args[2]) : m->code);
            if (!t) {
                if (!insert) {
                    return ZOIB_EMODULE;
                }
                INVALID("unknown or ambiguous type");
            }
            if (insert) {
                edit.code = t->code;
            }
            const struct module_spec *s = module_spec(t);
            for (int i = insert ? 3 : 2; i < n; ++i) {
                if (!strncasecmp(args[i], "color=", 6)) {
                    uint32_t color;
                    if (colored || !palette(t, args[i] + 6, insert, &color)) {
                        INVALID("invalid or duplicate color");
                    }
                    if (color && !(e->features & ZOIB_PATCH_COLOR)) {
                        return ZOIB_ENOTSUP;
                    }
                    edit.color = color;
                    colored = 1;
                } else if (!setting(t, s, &edit, args[i])) {
                    INVALID("invalid or duplicate option");
                }
            }
            if (insert && !colored && (e->features & ZOIB_PATCH_COLOR)) {
                edit.color = class_color(t);
            }
            if (insert && edit.first.key == 40) {
                if (!s) {
                    return ZOIB_ENOTSUP;
                }
                rc = place(&e->graph, &edit.first, preview(s, &edit, 0), NULL);
                if (rc != ZOIB_OK) {
                    return rc;
                }
            }
        }
    }
    return zoib_patch_edit(e->patch, &edit);
}
