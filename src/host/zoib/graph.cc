/* Line commands resolve against the last published observation. Never rebase an edit. */
#include "editor.hh"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *decimal(const char *p, uint32_t limit, uint32_t *value)
{
    uint32_t n = 0;
    if (*p < '0' || *p > '9') {
        return nullptr;
    }
    do {
        unsigned digit = *p++ - '0';
        if (digit > limit || n > (limit - digit) / 10) {
            return nullptr;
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
    *pos = {(uint8_t)page, (uint8_t)key, 0};
    return 1;
}

static const zoibpatch_module *module(const editor *g, const char *s, zoib_port *pos)
{
    uint32_t id = 0;
    if (*s == '@') {
        if (!patch_number(s + 1, UINT32_MAX, &id) || !id) {
            return nullptr;
        }
    } else if (!position(s, pos, 0)) {
        return nullptr;
    }
    const auto *m = id ? g->find(id) : g->owner(*pos);
    if (!m) return nullptr;
    *pos = {m->node.page, m->node.key, 0};
    return m;
}

static int port(const editor *g, char *s, zoib_port *result)
{
    char *sep = *s == '@' ? strpbrk(s, ":.") : strrchr(s, ':');
    if (!sep) {
        return 0;
    }
    int label = *sep == '.';
    *sep++ = 0;
    uint32_t jack = 0;
    auto *m = module(g, s, result);
    if (!m || (!label && !patch_number(sep, 127, &jack))) {
        return 0;
    }
    unsigned matches = 0;
    for (auto &j : std::span(m->jacks, m->jack_count)) {
        if (label ? named(j.name.text, sep) : j.port.jack == jack) {
            *result = j.port;
            ++matches;
        }
    }
    return matches == 1;
}

static const zoib_jack *jack_at(const editor *e, zoib_port p)
{
    auto *m = e->owner(p);
    if (m) for (auto &j : std::span(m->jacks, m->jack_count)) if (j.port.jack == p.jack) return &j;
    return nullptr;
}

static const struct zoib_parameter *parameter(const struct editor *e, char *s)
{
    zoib_address a{};
    char *slash = strchr(s, '/');
    if (slash) {
        *slash++ = 0;
        a.cable = 1;
        if (!port(e, slash, &a.second)) {
            return nullptr;
        }
    }
    if (!port(e, s, &a.first)) {
        return nullptr;
    }
    for (const auto &p : e->params()) if (!zoib::order(p.address, a)) return &p;
    return nullptr;
}

static zoib_result collect_type(void *ctx, const struct zoib_type *type)
{
    auto *c = (catalogue *)ctx;
    if (type->code >= TYPE_CODE_LIMIT || c->view().size() >= TYPE_CODE_LIMIT) return ZOIB_EBADMSG;
    return c->append({type, 1});
}

static zoib_result catalog(struct editor *e)
{
    if (e->types) return ZOIB_OK;
    catalogue next;
    zoib_result rc = zoib_patch_types(e->patch, collect_type, &next);
    if (rc == ZOIB_OK) e->types.emplace(std::move(next));
    return rc;
}

static const struct zoib_type *type_by_code(const struct editor *e, uint16_t code)
{
    for (const auto &t : e->types->view()) if (t.code == code) return &t;
    return nullptr;
}

/* Resolve names in exactly one catalogue: pedal for commands, built-in for help. */
static uint16_t type_code(const struct editor *e, const char *name)
{
    uint32_t raw;
    if (*name && !name[strspn(name, "0123456789")]) {
        return patch_number(name, TYPE_CODE_LIMIT - 1, &raw) ? raw : TYPE_CODE_LIMIT;
    }
    uint16_t found = TYPE_CODE_LIMIT;
    auto types = e ? e->types->view() : std::span<const zoib_type>{};
    size_t count = types.size();
    const auto *builtins = e ? nullptr : zoibpatch_catalogue(&count);
    for (size_t i = 0; i < count; ++i) {
        if (named(e ? types[i].name.text : builtins[i].name, name)) {
            if (found != TYPE_CODE_LIMIT) {
                return TYPE_CODE_LIMIT;
            }
            found = e ? types[i].code : builtins[i].code;
        }
    }
    return found;
}

static const char *choice(const zoib_type *t, const zoibpatch_type *s, unsigned i, unsigned j)
{
    if (s) {
        return s->options[i].labels[j];
    }
    const struct zoib_option *o = t->options + i;
    return o->named ? o->choices[j].text : nullptr;
}

/* Fall back to the pedal's labels and numeric ranges for unknown types. */
static void show_type(unsigned code, const zoibpatch_type *s, const zoib_type *t)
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
        *color = (unsigned)class_color(t);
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

static int setting(const zoib_type *t, const zoibpatch_type *s, zoib_edit *edit, char *arg)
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
    const char *text = n ? patch_topic(args[0]) : nullptr;
    const struct patch_verb *verb = n ? patch_verb(args[0]) : nullptr;
    int commands = n && !strcmp(args[0], "commands");
    int list = n && !strcmp(args[0], "modules");
    const zoibpatch_type *s = nullptr;
    zoibpatch_layout layout;
    zoib_edit edit{};
    if (text || verb || commands || list) {
        if (n != 1) {
            INVALID("expected one help topic");
        }
    } else if (n) {
        edit.code = type_code(nullptr, args[0]);
        s = known_spec(edit.code);
        if (!s) {
            INVALID("unknown help topic or ambiguous type; use a code from help modules");
        }
        for (int i = 1; i < n; ++i) {
            if (!setting(nullptr, s, &edit, args[i])) {
                INVALID("invalid or duplicate option");
            }
        }
        if (auto rc = preview(s, &edit, &layout)) return rc;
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
            size_t count;
            auto *items = zoibpatch_catalogue(&count);
            for (auto &item : std::span(items, count)) {
                printf("type %u ", item.code);
                print_label(item.name);
                putchar('\n');
            }
        } else {
            show_type(edit.code, s, nullptr);
            print_layout(layout);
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

static zoib_result place(const editor *e, zoib_port *pos, unsigned need, uint32_t omit)
{
    zoibpatch_grid grid;
    if (auto rc = zoibpatch_grid_read(e->view, pos->page, omit, &grid)) return rc;
    return zoibpatch_place(&grid, need, &pos->key);
}

static void node_row(const struct zoib_node *m)
{
    printf("@%u %u:%u ", m->id, m->page, m->key);
    print_label(m->name.text);
    putchar('\n');
}

static void grid(const editor *e, unsigned page, const uint32_t cells[40])
{
    printf("begin grid %u %u\n", page, e->view->observed.revision);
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
    for (auto &m : e->modules()) if (m.node.page == page) node_row(&m.node);
    puts("end");
}


/* One row per source jack; take strengths from the current parameter view,
 * not the graph download (gain changes do not advance the revision). */
static zoib_result flow(const struct editor *e)
{
    printf("begin flow %u\n", e->view->observed.revision);
    for (auto &m : e->modules()) node_row(&m.node);
    const struct zoib_jack *last = nullptr;
    for (const auto &param : e->params()) {
        const auto *p = &param;
        if (!p->address.cable) {
            continue;
        }
        struct zoib_port a = p->address.first, b = p->address.second;
        auto *src = e->owner(a), *dst = e->owner(b);
        const struct zoib_jack *j = jack_at(e, a);
        if (!src || !dst || !j) {
            return ferror(stdout) ? ZOIB_EIO : ZOIB_EBADMSG;
        }
        if (last != j) {
            if (last) {
                putchar('\n');
            }
            printf("%s @%u:%u ->", j->audio ? "audio" : "cv", src->node.id, a.jack);
            last = j;
        }
        printf(" @%u:%u", dst->node.id, b.jack);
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
        !port(e, args[1], &pos)) {
        INVALID("cv PORT [1..16]");
    }
    const struct zoib_jack *j = jack_at(e, pos);
    if (!j || j->audio) {
        INVALID("expected a CV input or output");
    }
    if (!(e->features & ZOIB_PATCH_CV)) {
        return ZOIB_ENOTSUP;
    }
    struct zoib_cv sample;
    int32_t low = INT32_MAX, high = INT32_MIN;
    for (uint32_t i = 0; i < count; ++i) {
        zoib_result rc = zoib_patch_cv(e->patch, &pos, e->view->observed.revision, &sample);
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
    *problem = nullptr;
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
        uint32_t page = e->view->observed.page;
        zoibpatch_grid page_grid;
        if (n > 2 || (n == 2 && !patch_number(args[1], 63, &page))) {
            INVALID("grid PAGE (0..63)");
        }
        if (page > 63) {
            return ZOIB_EINVAL;
        }
        zoib_result rc = zoibpatch_grid_read(e->view, page, 0, &page_grid);
        if (rc != ZOIB_OK) {
            return rc;
        }
        grid(e, page, page_grid.cells);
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
        const zoibpatch_module *m = nullptr;
        if (n > 1 && args[1][0] == '@' && !(m = module(e, args[1], &pos))) {
            INVALID("unknown module");
        }
        const struct zoib_type *one = nullptr;
        if (n > 1) {
            one = type_by_code(e, m ? m->node.code : type_code(e, args[1]));
            if (!one) {
                if (m) {
                    return ZOIB_EMODULE;
                }
                INVALID("unknown or ambiguous type");
            }
        }
        auto *s = one ? zoibpatch_match(one) : nullptr;
        zoib_edit edit{};
        if (one) edit.code = one->code;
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
                if (m->node.options[i] >= s->options[i].count) {
                    return ZOIB_EOPTIONS;
                }
                edit.options[i] = m->node.options[i];
                edit.mask |= 1u << i;
            }
        }
        zoibpatch_layout layout;
        if (s && (rc = preview(s, &edit, &layout))) return rc;
        puts("begin types");
        for (const auto &t : e->types->view()) {
            if (!one || one == &t) show_type(t.code, one ? s : zoibpatch_match(&t), &t);
        }
        if (one && (e->features & ZOIB_PATCH_COLOR)) {
            unsigned color = m ? m->node.color : (unsigned)class_color(one);
            printf("color %u %s\n", color, color_name(color) ? color_name(color) : "unknown");
        }
        if (s) {
            print_layout(layout);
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
                const auto *m = e->owner(p->address.first);
                const auto *type = m ? type_by_code(e, m->node.code) : nullptr;
                if (!knob_value(m, type, p, args[2], &value)) {
                    INVALID("expected 0..65535, 0..1cv, 0..100% or jack units");
                }
            }
        }
        return zoib_patch_set_at(e->patch, &p->address, value, old, e->view->observed.revision);
    }

    static const char *const names[] = { "insert", "delete", "move", "configure", "connect", "disconnect" };
    int op = 0;
    while (op <= ZOIB_DISCONNECT && strcmp(names[op], cmd)) {
        ++op;
    }
    if (op > ZOIB_DISCONNECT) {
        INVALID("unknown command");
    }
    struct zoib_edit edit = { .revision = e->view->observed.revision, .operation = op };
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
            !port(e, args[1], &edit.first) || !port(e, args[2], &edit.second)) {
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
            zoib_wire wire = { edit.first, edit.second, (uint16_t)value };
            return zoib_patch_connect_at(e->patch, &wire, edit.revision);
        }
    } else {
        if (op == ZOIB_DELETE ? n != 2 : op == ZOIB_MOVE ? n != 3 : n < 3) {
            INVALID("wrong argument count");
        }
        const zoibpatch_module *m = nullptr;
        if (op == ZOIB_INSERT) {
            if (!position(args[1], &edit.first, 1)) {
                INVALID("invalid destination page:key");
            }
        } else {
            m = module(e, args[1], &edit.first);
            if (!m) {
                INVALID("unknown module");
            }
        }
        if (op == ZOIB_MOVE) {
            if (!position(args[2], &edit.second, 1)) {
                INVALID("invalid destination page:key");
            }
            if (edit.second.key == 40) {
                zoib_result rc = place(e, &edit.second, m->jack_count ? m->jack_count : 1, m->node.id);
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
            const struct zoib_type *t = type_by_code(e, insert ? type_code(e, args[2]) : m->node.code);
            if (!t) {
                if (!insert) {
                    return ZOIB_EMODULE;
                }
                INVALID("unknown or ambiguous type");
            }
            if (insert) {
                edit.code = t->code;
            }
            auto *s = zoibpatch_match(t);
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
                edit.color = (unsigned)class_color(t);
            }
            if (insert && edit.first.key == 40) {
                if (!s) {
                    return ZOIB_ENOTSUP;
                }
                zoibpatch_layout layout;
                if (auto failure = preview(s, &edit, &layout)) return failure;
                rc = place(e, &edit.first, layout.cells, 0);
                if (rc != ZOIB_OK) {
                    return rc;
                }
            }
        }
    }
    return zoib_patch_edit(e->patch, &edit);
}
