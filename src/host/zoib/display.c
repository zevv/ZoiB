/* Interpret complete PANEL commands, never the transient staging buffer. */
#include "display.h"
#include "wire/zbytes.h"
#include <stdio.h>
#include <string.h>

static void text(const char *p)
{
    printf(" \"");
    while (*p) {
        unsigned c = (unsigned char)*p++;
        if (c < 32 || c >= 127) {
            printf("\\x%02x", c);
        } else {
            if (c == '"' || c == '\\') putchar('\\');
            putchar(c);
        }
    }
    putchar('"');
}

/* The PIC scrolls locally. Report its settled four-row window, not the
 * blocks that the Blackfin prefetches into the sixteen-slot cache. */
unsigned display_top(const struct display_menu *m)
{
    if (m->count <= 4 || m->cursor <= 1) return 0;
    unsigned cursor = (unsigned)m->cursor;
    return cursor > m->count - 4 ? m->count - 4 : cursor - 1;
}

const char *display_label(const struct display_menu *m, unsigned index)
{
    const struct display_row *r = &m->rows[index % 16];
    return r->valid && r->index == index ? r->label : NULL;
}

/* Only text output needs to coalesce changes, and only within one batch. */
struct menu_delta { bool rows, cursor; };

static void selection(const struct display_menu *m, struct menu_delta *delta)
{
    /* The header and prefetched blocks may arrive one poll before the
     * first cursor. They do not determine the visible window. */
    if (!m->selected) return;
    if (delta->rows) {
        unsigned first = display_top(m);
        int line = 0;
        for (unsigned i = first; i < first + 4 && i < m->count; ++i) {
            const char *label = display_label(m, i);
            if (!label) {
                if (line) putchar('\n');
                line = 0;
                continue;
            }
            if (!line) printf("display rows %u", i);
            text(label);
            line = 1;
        }
        if (line) putchar('\n');
        delta->rows = false;
    }
    if (!delta->cursor) return;
    printf("display cursor %d", m->cursor);
    const char *label = display_label(m, (unsigned)m->cursor);
    if (label) text(label);
    putchar('\n');
    delta->cursor = false;
}

static void rows(struct display_menu *m, const uint8_t *p, unsigned n, struct menu_delta *delta)
{
    unsigned first = zget_le(p, 2), count = 0;
    unsigned visible = display_top(m);
    for (unsigned i = 2; i < n && p[i] && count < 4; ++i) {
        unsigned index = first + count;
        if (m->count && index >= m->count) break; /* padded last block */
        ++count;
        struct display_row row = { .index = index, .valid = 1 };
        unsigned start = i;
        while (i < n && p[i] && p[i] != '\n') ++i;
        unsigned size = i - start;
        if (size >= sizeof row.label) size = sizeof row.label - 1;
        memcpy(row.label, p + start, size);
        const char *old = display_label(m, index);
        if (!old || strcmp(old, row.label)) {
            m->rows[index % 16] = row;
            if (index >= visible && index < visible + 4) delta->rows = true;
            if (m->selected && (unsigned)m->cursor == index) delta->cursor = true;
        }
        if (i == n || !p[i]) break;
    }
}

static void describe(const struct display_screen *s)
{
    printf("display ");
    switch (s->kind) {
    case SCREEN_GRID:
        printf("grid preset %u", s->grid.preset);
        text(s->grid.name);
        printf(" page %u", s->grid.page);
        text(s->grid.title);
        printf(" undo %u", s->grid.undo);
        break;
    case SCREEN_CONNECTION:
        printf("connection");
        text(s->cable.from); text(s->cable.output);
        printf(" ->");
        text(s->cable.to); text(s->cable.input); text(s->cable.value);
        break;
    case SCREEN_POPUP: printf("popup"); text(s->message); break;
    case SCREEN_BLANK: printf("blank"); break;
    case SCREEN_SLIDER:
        printf("slider");
        text(s->slider.title); text(s->slider.subtitle); text(s->slider.value);
        printf(" page %u", s->slider.page);
        break;
    case SCREEN_SCOPE:
        printf("scope");
        text(s->scope.title); text(s->scope.subtitle);
        printf(" mode %u", s->scope.mode);
        break;
    case SCREEN_PROMPT: printf("prompt"); text(s->edit.prompt); break;
    case SCREEN_EDIT:
        printf("edit"); text(s->edit.value);
        printf(" cursor %u", s->edit.cursor);
        break;
    case SCREEN_LIST: printf("list %u", s->menu.count); text(s->menu.title); break;
    case SCREEN_UNKNOWN: break;
    }
    putchar('\n');
}

enum change { VIEW, ROWS, CURSOR, STYLE, OTHER };

/* Input records are complete. zpanel_base checks the payload sizes and
 * marks the commands that replace all previous state. Each fixed-width
 * string has one extra byte, kept zero even when the field is full. */
static enum change update(struct display_screen *s, const uint8_t *record, struct menu_delta *delta)
{
    unsigned cmd = record[0], n = record[1];
    const uint8_t *p = record + 2;
    if (cmd == 0x18 && n == 17) {
        if (s->kind != SCREEN_PROMPT && s->kind != SCREEN_EDIT) memset(s, 0, sizeof *s);
        s->kind = SCREEN_EDIT;
        memcpy(s->edit.value, p, 16);
        s->edit.cursor = p[16];
        return VIEW;
    }
    if ((cmd == 0x2c && n >= 3) || (cmd == 0x2d && n == 2) || (cmd == 0x2e && n == 1)) {
        if (s->kind != SCREEN_LIST) *s = (struct display_screen){ .kind = SCREEN_LIST };
        struct display_menu *m = &s->menu;
        if (cmd == 0x2c) {
            rows(m, p, n, delta);
            return ROWS;
        }
        if (cmd == 0x2e) {
            m->style = p[0];
            return STYLE;
        }
        int cursor = (int16_t)zget_le(p, 2);
        if (!m->selected || m->cursor != cursor) {
            unsigned first = display_top(m);
            m->cursor = cursor;
            if (!m->selected || display_top(m) != first) delta->rows = true;
            m->selected = delta->cursor = true;
        }
        return CURSOR;
    }
    *delta = (struct menu_delta){0};
    memset(s, 0, sizeof *s);
    if (!zpanel_base(cmd, n)) return OTHER;
    switch (cmd) {
    case 0x00: s->kind = SCREEN_BLANK; break;
    case 0x01:
        s->kind = SCREEN_GRID;
        s->grid.preset = p[0];
        memcpy(s->grid.name, p + 1, 16);
        memcpy(s->grid.title, p + 17, 16);
        s->grid.page = p[33];
        s->grid.undo = zget_le(p + 36, 2);
        break;
    case 0x07:
        s->kind = SCREEN_CONNECTION;
        memcpy(s->cable.from, p, 32); memcpy(s->cable.output, p + 32, 16);
        memcpy(s->cable.to, p + 48, 32); memcpy(s->cable.input, p + 80, 16);
        memcpy(s->cable.value, p + 96, 16);
        break;
    case 0x0f:
        s->kind = SCREEN_POPUP;
        memcpy(s->message, p, n);
        break;
    case 0x13:
        s->kind = SCREEN_SLIDER;
        memcpy(s->slider.title, p, 16); memcpy(s->slider.subtitle, p + 16, 16);
        memcpy(s->slider.value, p + 32, 16);
        s->slider.flags = p[48]; s->slider.knob = p[49];
        s->slider.cv = p[50]; s->slider.page = p[51];
        break;
    case 0x15:
        s->kind = SCREEN_SCOPE;
        memcpy(s->scope.title, p, 16); memcpy(s->scope.subtitle, p + 16, 16);
        s->scope.mode = p[32];
        break;
    case 0x17:
        s->kind = SCREEN_PROMPT;
        memcpy(s->edit.prompt, p, 16);
        break;
    case 0x2b:
        s->kind = SCREEN_LIST;
        s->menu.count = zget_le(p, 2);
        memcpy(s->menu.title, p + 2, 24);
        break;
    default: return OTHER;
    }
    return VIEW;
}

static void other(const uint8_t *record)
{
    unsigned cmd = record[0], n = record[1];
    const uint8_t *p = record + 2;
    if (cmd == 0x12 && !n) puts("display clear");
    else if (cmd == 0x1a && n == 1) printf("display scroll %d\n", (int8_t)p[0]);
    else if (cmd == 0x11 || (cmd == 0x19 && n == 52)) {
        char line[256] = {0};
        if (cmd == 0x11) printf("display log");
        else {
            printf("display chunk %u", zget_le(p, 2));
            p += 2;
            n -= 2;
        }
        memcpy(line, p, n);
        text(line);
        putchar('\n');
    } else printf("display cmd %02x len %u\n", cmd, n);
}

static void apply(struct display_screen *s, const struct display_batch *batch, bool emit)
{
    struct menu_delta delta = {0};
    for (unsigned i = 0; i < batch->size; i += 2u + batch->bytes[i + 1]) {
        const uint8_t *record = batch->bytes + i;
        enum change change = update(s, record, &delta);
        if (!emit) continue;
        switch (change) {
        case VIEW: describe(s); break;
        case ROWS: break;
        case CURSOR: if (batch->kind == DISPLAY_CHANGES) selection(&s->menu, &delta); break;
        case STYLE: printf("display style %u\n", s->menu.style); break;
        case OTHER: other(record); break;
        }
    }
    if (emit && s->kind == SCREEN_LIST) selection(&s->menu, &delta);
}

void display_print(struct display_screen *s, const struct display_batch *batch)
{
    if (batch->kind == DISPLAY_GAP) {
        *s = (struct display_screen){0};
        puts("display unsynced");
    }
    apply(s, batch, true);
}

zoib_result display_snapshot(struct display_screen *s, const struct display_batch *batch)
{
    if (batch->kind != DISPLAY_SNAPSHOT || !batch->size) return ZOIB_ESTALE;
    apply(s, batch, false);
    /* The prompt only sets up text entry; the edit command draws it. */
    if (s->kind == SCREEN_PROMPT) return ZOIB_ESTALE;
    return s->kind == SCREEN_UNKNOWN ? ZOIB_ENOTSUP : ZOIB_OK;
}

/* A broken optional observer must not take the patch editor down. Retry
 * overruns at the next refresh; report other failures once per session. */
zoib_result display_poll(struct display_watch *w)
{
    if (!w->session) return ZOIB_OK;
    struct display_batch batch;
    zoib_result rc = display_read(w->session, &w->cursor, &batch);
    if (rc == ZOIB_EBUSY) return ZOIB_OK;
    if (rc != ZOIB_OK) {
        w->session = NULL;
        return batch.kind == DISPLAY_UNAVAILABLE ? ZOIB_OK : rc;
    }
    display_print(&w->screen, &batch);
    return ZOIB_OK;
}
