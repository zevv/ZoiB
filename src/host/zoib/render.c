/* Approximate a settled OLED frame in 64x16 Unicode Braille cells. */
#include "display.h"
#include <stdio.h>
#include <string.h>

/* Printable ASCII. Five columns per glyph, top pixel in the low bit. */
static const uint8_t font[95][5] = {
    {0}, {0,0,95,0,0}, {0,7,0,7,0}, {20,127,20,127,20},
    {36,42,127,42,18}, {35,19,8,100,98}, {54,73,86,32,80}, {0,0,7,0,0},
    {0,28,34,65,0}, {0,65,34,28,0}, {20,8,62,8,20}, {8,8,62,8,8},
    {0,80,48,0,0}, {8,8,8,8,8}, {0,96,96,0,0}, {32,16,8,4,2},
    /* 0..9 */
    {62,81,73,69,62}, {0,66,127,64,0}, {98,81,73,73,70}, {34,65,73,73,54},
    {24,20,18,127,16}, {39,69,69,69,57}, {60,74,73,73,48}, {1,113,9,5,3},
    {54,73,73,73,54}, {6,73,73,41,30}, {0,54,54,0,0}, {0,86,54,0,0},
    {8,20,34,65,0}, {20,20,20,20,20}, {0,65,34,20,8}, {2,1,81,9,6},
    /* @ A..Z */
    {62,65,93,85,30}, {126,9,9,9,126}, {127,73,73,73,54}, {62,65,65,65,34},
    {127,65,65,34,28}, {127,73,73,73,65}, {127,9,9,9,1}, {62,65,73,73,122},
    {127,8,8,8,127}, {0,65,127,65,0}, {32,64,65,63,1}, {127,8,20,34,65},
    {127,64,64,64,64}, {127,2,12,2,127}, {127,4,8,16,127}, {62,65,65,65,62},
    {127,9,9,9,6}, {62,65,81,33,94}, {127,9,25,41,70}, {38,73,73,73,50},
    {1,1,127,1,1}, {63,64,64,64,63}, {31,32,64,32,31}, {63,64,56,64,63},
    {99,20,8,20,99}, {3,4,120,4,3}, {97,81,73,69,67}, {0,127,65,65,0},
    {2,4,8,16,32}, {0,65,65,127,0}, {4,2,1,2,4}, {64,64,64,64,64},
    /* ` a..z */
    {0,1,2,0,0}, {32,84,84,84,120}, {127,72,68,68,56}, {56,68,68,68,40},
    {56,68,68,72,127}, {56,84,84,84,24}, {8,126,9,1,2}, {12,82,82,82,62},
    {127,8,4,4,120}, {0,68,125,64,0}, {32,64,68,61,0}, {127,16,40,68,0},
    {0,65,127,64,0}, {124,4,120,4,120}, {124,8,4,4,120}, {56,68,68,68,56},
    {124,20,20,20,8}, {8,20,20,24,124}, {124,8,4,4,8}, {72,84,84,84,36},
    {4,63,68,64,32}, {60,64,64,32,124}, {28,32,64,32,28}, {60,64,48,64,60},
    {68,40,16,40,68}, {12,80,80,80,60}, {68,100,84,76,68}, {8,54,65,65,0},
    {0,0,127,0,0}, {0,65,65,54,8}, {8,4,8,16,8}
};

typedef uint8_t frame[BRAILLE_ROWS][BRAILLE_COLS];

static void dot(frame f, int x, int y, int invert)
{
    static const uint8_t mask[4][2] = {{1,8}, {2,16}, {4,32}, {64,128}};
    if ((unsigned)x >= BRAILLE_COLS * 2 || (unsigned)y >= BRAILLE_ROWS * 4) return;
    uint8_t bit = mask[y % 4][x % 2];
    if (invert) f[y / 4][x / 2] ^= bit;
    else f[y / 4][x / 2] |= bit;
}

static void rule(frame f, int x, int y, int width)
{
    for (int i = 0; i < width; ++i) dot(f, x + i, y, 0);
}

static void label(frame f, int x, int y, const char *s, int scale)
{
    for (; *s && x < 128; ++s, x += 6 * scale) {
        unsigned c = (unsigned char)*s;
        if (c < 32 || c > 126) c = '?';
        const uint8_t *g = font[c - 32];
        for (int i = 0; i < 5 * scale; ++i) {
            for (int j = 0; j < 7 * scale; ++j) {
                if (g[i / scale] & (1 << (j / scale))) dot(f, x + i, y + j, 0);
            }
        }
    }
}

static void center(frame f, int x, int y, const char *s, int scale)
{
    int left = x - 3 * scale * (int)strlen(s);
    label(f, left < 0 ? 0 : left, y, s, scale);
}

static void page(frame f, unsigned n)
{
    char buf[12];
    if (n == 127) strcpy(buf, "Eu");
    else snprintf(buf, sizeof buf, "%u", n);
    int w = 6 * (int)strlen(buf) + 4;
    label(f, 2, 2, buf, 1);
    rule(f, 0, 0, w); rule(f, 0, 10, w);
    for (int y = 1; y < 10; ++y) {
        dot(f, 0, y, 0); dot(f, w - 1, y, 0);
    }
}

static zoib_result list(frame f, const struct display_menu *m)
{
    if (!m->selected || (unsigned)m->cursor >= m->count) return ZOIB_ESTALE;
    center(f, 64, 0, m->title, 1);
    rule(f, 0, 8, 128);
    unsigned first = display_top(m);
    for (unsigned i = 0; i < 4 && first + i < m->count; ++i) {
        const char *row = display_label(m, first + i);
        if (!row) return ZOIB_ESTALE;
        int y = 16 + 13 * i;
        label(f, 8, y, row, 1);
        if (first + i != (unsigned)m->cursor) continue;
        for (int j = 0; j < 7; ++j) rule(f, j < 4 ? j : 6 - j, y + j, 2);
        const char *colon = strchr(row, ':');
        if (m->style == 1 && colon) {
            for (int x = 8 + 6 * (int)(colon + 1 - row); x < 128; ++x) {
                for (int j = -1; j <= 7; ++j) dot(f, x, y + j, 1);
            }
        }
    }
    return ZOIB_OK;
}

static void popup(frame f, const char *s)
{
    char lines[8][22] = {0};
    int count = 0;
    while (*s && count < 8) {
        size_t n = strcspn(s, "\n");
        if (n > 21) {
            n = 21;
            while (n && s[n] != ' ') --n;
            if (!n) n = 21;
        }
        memcpy(lines[count++], s, n);
        s += n;
        while (*s == ' ') ++s;
        if (*s == '\n') ++s;
    }
    for (int i = 0; i < count; ++i) center(f, 64, 32 - 4 * count + 8 * i, lines[i], 1);
}

static void endpoint(frame f, int x, const char *name, const char *jack)
{
    char buf[11];
    for (int i = 0; i < 4 && *name; ++i) {
        int n = snprintf(buf, sizeof buf, "%.10s", name);
        label(f, x, i * 8, buf, 1);
        name += n;
    }
    snprintf(buf, sizeof buf, "%.10s", jack);
    label(f, x, 33, buf, 1);
}

static zoib_result draw(frame f, const struct display_screen *s)
{
    char buf[24];
    switch (s->kind) {
    case SCREEN_LIST: return list(f, &s->menu);
    case SCREEN_BLANK: break;
    case SCREEN_GRID: {
        snprintf(buf, sizeof buf, "%u", s->grid.preset);
        int digits = (int)strlen(buf), width = 6 * (int)strlen(s->grid.name);
        int scale = 4;
        while (scale > 1 && 6 * digits * scale + width > 128) --scale;
        int split = width > 80 ? 128 - width : 48;
        if (split < 6 * digits * scale) split = 6 * digits * scale;
        center(f, split / 2, 33 - 7 * scale / 2, buf, scale);
        scale = split + 2 * width <= 128 ? 2 : 1;
        center(f, (128 + split) / 2, 32 - 4 * scale, s->grid.name, scale);
        if ((unsigned char)s->grid.title[0] != 127) {
            page(f, s->grid.page);
            label(f, 24, 2, s->grid.title, 1);
        }
        snprintf(buf, sizeof buf, "undos:%03u", s->grid.undo);
        label(f, 0, 56, buf, 1);
        break;
    }
    case SCREEN_CONNECTION:
        endpoint(f, 0, s->cable.from, s->cable.output);
        endpoint(f, 68, s->cable.to, s->cable.input);
        label(f, 61, 17, ">", 1);
        center(f, 64, 45, s->cable.value, strlen(s->cable.value) <= 10 ? 2 : 1);
        break;
    case SCREEN_POPUP: popup(f, s->message); break;
    case SCREEN_SLIDER: {
        page(f, s->slider.page);
        center(f, 74, 2, s->slider.title, 1);
        center(f, 64, 12, s->slider.subtitle, 1);
        center(f, 64, 24, s->slider.value, strlen(s->slider.value) <= 10 ? 2 : 1);
        rule(f, 0, 48, 128);
        int x = 121 * s->slider.knob / 255;
        for (int i = 0; i < 4; ++i) rule(f, x + i, 44 + i, 7 - 2 * i);
        if (s->slider.flags & 2) label(f, 1 + 121 * s->slider.cv / 255, 47, "o", 1);
        if (s->slider.flags & 1) {
            label(f, 0, 56, "-1", 1);
            label(f, 62, 56, "0", 1);
        } else label(f, 0, 56, "0", 1);
        label(f, 122, 56, "1", 1);
        break;
    }
    case SCREEN_SCOPE: /* Samples and live meters are not in PANEL history. */
        center(f, 64, 0, s->scope.title, 1);
        center(f, 64, 9, s->scope.subtitle, 1);
        break;
    case SCREEN_EDIT: {
        center(f, 64, 4, s->edit.prompt, 1);
        int len = (int)strlen(s->edit.value);
        int scale = len < 10 ? 2 : 1;
        int x = 64 - 3 * scale * len;
        label(f, x, 26, s->edit.value, scale);
        rule(f, x + 6 * scale * s->edit.cursor, 27 + 7 * scale, 5 * scale);
        break;
    }
    default: return ZOIB_ENOTSUP;
    }
    return ZOIB_OK;
}

zoib_result display_render(const struct display_screen *s, char out[BRAILLE_BYTES])
{
    frame f = {0};
    zoib_result rc = draw(f, s);
    if (rc != ZOIB_OK) return rc;
    for (int y = 0; y < BRAILLE_ROWS; ++y) {
        for (int x = 0; x < BRAILLE_COLS; ++x) {
            unsigned dots = f[y][x];
            *out++ = (char)0xe2;
            *out++ = (char)(0xa0 | (dots >> 6));
            *out++ = (char)(0x80 | (dots & 63));
        }
        *out++ = '\n';
    }
    return ZOIB_OK;
}
