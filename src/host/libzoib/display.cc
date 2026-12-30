#include "display.h"
#include "wire/zbytes.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

zoib_result zoib_display_create(zoib_session *session, zoib_display **out)
{
    if (!session || !out) return ZOIB_EINVAL;
    zoib_display *d = (zoib_display *)calloc(1, sizeof *d);
    if (!d) return ZOIB_ENOMEM;
    d->session = session;
    *out = d;
    return ZOIB_OK;
}

void zoib_display_destroy(zoib_display *d) { free(d); }

/* The PIC scrolls locally. Use its settled viewport, not prefetch order. */
unsigned display_top(const struct display_menu *m)
{
    if (m->count <= 4 || m->cursor <= 1) return 0;
    return m->cursor > m->count - 4 ? m->count - 4 : m->cursor - 1;
}

const char *display_label(const struct display_menu *m, unsigned index)
{
    const struct display_row *r = &m->rows[index % 16];
    return r->valid && r->index == index ? r->label : nullptr;
}

static void rows(struct display_menu *m, const uint8_t *p, unsigned n)
{
    unsigned first = zget_le(p, 2), count = 0;
    for (unsigned i = 2; i < n && p[i] && count < 4; ++i) {
        if (p[i] == '\n') continue;
        unsigned index = first + count++;
        if (index >= m->count) break;
        unsigned start = i;
        while (i < n && p[i] && p[i] != '\n') ++i;
        struct display_row *r = &m->rows[index % 16];
        *r = { .index = index, .valid = true };
        unsigned size = i - start;
        if (size >= sizeof r->label) size = sizeof r->label - 1;
        memcpy(r->label, p + start, size);
        if (i == n || !p[i]) break;
    }
}

static void page_name(char out[4], uint8_t page)
{
    if (page == 127) strcpy(out, "Eu");
    else snprintf(out, 4, "%u", page);
}

/* Only a complete base can restore state after a gap. Fixed-width wire
 * strings have an extra byte in the zeroed screen, even for full fields. */
static void update(struct display_screen *s, const uint8_t *record)
{
    unsigned cmd = record[0], n = record[1];
    const uint8_t *p = record + 2;
    if (cmd == 0x18 && n == 17 && (s->kind == ScreenKind::Prompt || s->kind == ScreenKind::Edit)) {
        s->kind = ScreenKind::Edit;
        memcpy(s->edit.value, p, 16);
        s->edit.cursor = p[16];
        return;
    }
    if (s->kind == ScreenKind::List) {
        struct display_menu *m = &s->menu;
        if (cmd == 0x2c && n >= 3) {
            rows(m, p, n);
            return;
        }
        if (cmd == 0x2e && n == 1) {
            m->style = p[0];
            return;
        }
        if (cmd == 0x2d && n == 2) {
            int cursor = (int16_t)zget_le(p, 2);
            m->cursor = cursor < 0 ? 0 : (unsigned)cursor;
            m->selected = true;
            return;
        }
    }
    if (!zpanel_base(cmd, n)) {
        if (s->kind != ScreenKind::Unsynced) s->kind = ScreenKind::Unknown;
        return;
    }
    memset(s, 0, sizeof *s);
    switch (cmd) {
    case 0x00: s->kind = ScreenKind::Blank; break;
    case 0x01:
        s->kind = ScreenKind::Grid;
        snprintf(s->grid.preset, sizeof s->grid.preset, "%u", p[0]);
        memcpy(s->grid.name, p + 1, 16);
        if (p[33] != 255) {
            page_name(s->grid.page, p[33]);
            if (p[17] != 127) memcpy(s->grid.title, p + 17, 16);
        }
        if (zget_le(p + 34, 2) != 0xffff)
            snprintf(s->grid.footer, sizeof s->grid.footer, "undos:%03d", (int16_t)zget_le(p + 36, 2));
        break;
    case 0x07:
        s->kind = ScreenKind::Connection;
        memcpy(s->cable.from, p, 32); memcpy(s->cable.output, p + 32, 16);
        memcpy(s->cable.to, p + 48, 32); memcpy(s->cable.input, p + 80, 16);
        memcpy(s->cable.value, p + 96, 16);
        break;
    case 0x0f:
        s->kind = ScreenKind::Popup;
        memcpy(s->message, p, n);
        break;
    case 0x13:
        s->kind = ScreenKind::Slider;
        memcpy(s->slider.title, p, 16); memcpy(s->slider.subtitle, p + 16, 16);
        memcpy(s->slider.value, p + 32, 16);
        s->slider.flags = p[48]; s->slider.knob = p[49];
        s->slider.cv = p[50]; page_name(s->slider.page, p[51]);
        break;
    case 0x15:
        s->kind = ScreenKind::Scope;
        memcpy(s->scope.title, p, 16); memcpy(s->scope.subtitle, p + 16, 16);
        s->scope.mode = p[32];
        break;
    case 0x17:
        s->kind = ScreenKind::Prompt;
        memcpy(s->edit.prompt, p, 16);
        break;
    case 0x2b:
        s->kind = ScreenKind::List;
        s->menu.count = zget_le(p, 2);
        memcpy(s->menu.title, p + 2, 24);
        break;
    default: s->kind = ScreenKind::Unknown; break;
    }
}

/* Off-screen prefetch does not change either projection. Compare only the
 * settled window, including rows that disappeared through cache eviction. */
static bool menu_changed(const struct display_menu *a, const struct display_menu *b)
{
    if (a->selected != b->selected || a->cursor != b->cursor || a->style != b->style ||
        a->count != b->count || strcmp(a->title, b->title)) return true;
    if (!a->selected) return false;
    unsigned first = display_top(a);
    for (unsigned i = first; i < first + 4 && i < a->count; ++i) {
        const char *x = display_label(a, i), *y = display_label(b, i);
        if (!x || !y) {
            if (x != y) return true;
        } else if (strcmp(x, y)) return true;
    }
    return false;
}

zoib_result zoib_display_poll(zoib_display *d, int *changed)
{
    if (!d || !changed) return ZOIB_EINVAL;
    struct display_batch batch;
    zoib_result rc = display_read(d->session, &d->cursor, &batch);
    if (rc != ZOIB_OK) return rc;
    if (!batch.size && batch.kind == BatchKind::Changes) {
        *changed = 0;
        return ZOIB_OK;
    }
    /* Non-list views are zero-filled on every redraw. Preserve those bytes,
     * including padding, when comparing settled states. */
    struct display_screen before;
    memcpy(&before, &d->screen, sizeof before);
    if (batch.kind == BatchKind::Gap) memset(&d->screen, 0, sizeof d->screen);
    for (unsigned i = 0; i < batch.size; i += 2u + batch.bytes[i + 1])
        update(&d->screen, batch.bytes + i);
    if (batch.kind != BatchKind::Changes || before.kind != d->screen.kind) *changed = 1;
    else if (before.kind == ScreenKind::List) *changed = menu_changed(&before.menu, &d->screen.menu);
    else *changed = memcmp(&before, &d->screen, sizeof before) != 0;
    return ZOIB_OK;
}

/* Never publish a partial frame or visit a prefix of an incomplete menu. */
zoib_result display_ready(const struct display_screen *s)
{
    if (s->kind == ScreenKind::Unsynced || s->kind == ScreenKind::Prompt) return ZOIB_ESTALE;
    if (s->kind == ScreenKind::Unknown) return ZOIB_ENOTSUP;
    if (s->kind == ScreenKind::List) {
        const struct display_menu *m = &s->menu;
        if (!m->selected || m->cursor >= m->count) return ZOIB_ESTALE;
        unsigned first = display_top(m);
        for (unsigned i = first; i < first + 4 && i < m->count; ++i)
            if (!display_label(m, i)) return ZOIB_ESTALE;
    }
    return ZOIB_OK;
}

zoib_result zoib_display_text(const zoib_display *d, zoib_text_fn visit, void *context)
{
    if (!d || !visit) return ZOIB_EINVAL;
    const struct display_screen *s = &d->screen;
    zoib_result rc = display_ready(s);
    if (rc != ZOIB_OK) return rc;
    struct zoib_text text[5];
    unsigned n = 0;
    switch (s->kind) {
    case ScreenKind::Grid:
        text[n++] = { ZOIB_TEXT_ROLE_VALUE, s->grid.preset };
        text[n++] = { ZOIB_TEXT_ROLE_TITLE, s->grid.name };
        if (*s->grid.page) text[n++] = { ZOIB_TEXT_ROLE_VALUE, s->grid.page };
        if (*s->grid.title) text[n++] = { ZOIB_TEXT_ROLE_LABEL, s->grid.title };
        if (*s->grid.footer) text[n++] = { ZOIB_TEXT_ROLE_MESSAGE, s->grid.footer };
        break;
    case ScreenKind::Connection:
        text[n++] = { ZOIB_TEXT_ROLE_TITLE, s->cable.from };
        text[n++] = { ZOIB_TEXT_ROLE_LABEL, s->cable.output };
        text[n++] = { ZOIB_TEXT_ROLE_TITLE, s->cable.to };
        text[n++] = { ZOIB_TEXT_ROLE_LABEL, s->cable.input };
        text[n++] = { ZOIB_TEXT_ROLE_VALUE, s->cable.value };
        break;
    case ScreenKind::Popup:
        text[n++] = { ZOIB_TEXT_ROLE_MESSAGE, s->message };
        break;
    case ScreenKind::Slider:
        text[n++] = { ZOIB_TEXT_ROLE_TITLE, s->slider.title };
        text[n++] = { ZOIB_TEXT_ROLE_LABEL, s->slider.subtitle };
        text[n++] = { ZOIB_TEXT_ROLE_VALUE, s->slider.value };
        break;
    case ScreenKind::Scope:
        text[n++] = { ZOIB_TEXT_ROLE_TITLE, s->scope.title };
        text[n++] = { ZOIB_TEXT_ROLE_LABEL, s->scope.subtitle };
        break;
    case ScreenKind::Edit:
        text[n++] = { ZOIB_TEXT_ROLE_TITLE, s->edit.prompt };
        text[n++] = { ZOIB_TEXT_ROLE_VALUE, s->edit.value };
        break;
    case ScreenKind::List: {
        const struct display_menu *m = &s->menu;
        text[n++] = { ZOIB_TEXT_ROLE_TITLE, m->title };
        unsigned first = display_top(m);
        for (unsigned i = first; i < first + 4 && i < m->count; ++i)
            text[n++] = { i == m->cursor ? ZOIB_TEXT_ROLE_SELECTED : ZOIB_TEXT_ROLE_ITEM,
                                          display_label(m, i) };
        break;
    }
    default: break;
    }
    for (unsigned i = 0; i < n; ++i) {
        rc = visit(context, &text[i]);
        if (rc != ZOIB_OK) return rc;
    }
    return ZOIB_OK;
}
