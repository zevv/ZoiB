/* Command spelling, presentation and colour policy. */
#include "catalog.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const zoibpatch_type *known_spec(unsigned code)
{
    size_t n;
    auto *types = zoibpatch_catalogue(&n);
    for (size_t i = 0; i < n; ++i) if (types[i].code == code) return &types[i];
    return nullptr;
}

/* 5.41: module picker order at 0x10cdbac, names starting at 0x10cdbbc.
 * Zero is not a selectable colour. Policy belongs to the editor, not PATCHMID. */
const char *color_name(unsigned color)
{
    static const char *const names[] = { "panel", "blue", "green", "red", "yellow", "aqua",
        "magenta", "white", "orange", "lime", "surf", "sky", "purple", "pink", "peach", "mango" };
    return color <= (int)Color::Mango ? names[color] : nullptr;
}

Color class_color(const zoib_type *t)
{
    auto *s = zoibpatch_match(t);
    if (!s) return Color::Panel;
    switch (s->group) {
    case ZOIBPATCH_IO: return Color::White;
    case ZOIBPATCH_NONLINEAR: return Color::Red;
    case ZOIBPATCH_FILTER: return Color::Green;
    case ZOIBPATCH_ROUTING: return Color::Orange;
    case ZOIBPATCH_DELAY: return Color::Blue;
    case ZOIBPATCH_REVERB: return Color::Purple;
    case ZOIBPATCH_MODULATION: return Color::Aqua;
    case ZOIBPATCH_CLOCK: return Color::Lime;
    case ZOIBPATCH_PITCH: return Color::Magenta;
    case ZOIBPATCH_MIDI_IO: return Color::Sky;
    case ZOIBPATCH_DISPLAY: return Color::Panel;
    case ZOIBPATCH_CONTROL: return Color::Yellow;
    }
    return Color::Panel;
}

zoib_result preview(const zoibpatch_type *s, const zoib_edit *edit, zoibpatch_layout *out)
{
    uint8_t opts[ZOIB_OPTIONS]{};
    for (unsigned i = 0; i < s->count; ++i)
        opts[i] = edit->mask & (1u << i) ? edit->options[i] : s->options[i].initial;
    return zoibpatch_preview(s, opts, out);
}

void print_layout(const zoibpatch_layout &layout)
{
    for (unsigned i = 0; i < layout.type->count; ++i) {
        auto &o = layout.type->options[i];
        printf("option %u ", i);
        print_label(o.name);
        printf(" default %u selected %u ", o.initial, layout.options[i]);
        print_label(o.labels[layout.options[i]]);
        putchar('\n');
    }
    for (unsigned i = 0; i < layout.jack_count; ++i) {
        auto &j = layout.jacks[i];
        printf("jack %u %s %s ", j.index, j.audio ? "audio" : "cv", j.input ? "in" : "out");
        print_label(j.name);
        printf(" cell +%u", i);
        if (j.input && !j.audio) {
            printf(" default %u raw", j.initial);
            for (unsigned k = 0; k < j.unit_count; ++k) {
                auto &u = j.units[k];
                if (u.suffix) printf("|%s%s", u.suffix, u.hint ? u.hint : "");
            }
            for (unsigned k = 0; k < j.choice_count; ++k) printf("|%s", j.choices[k]);
        }
        putchar('\n');
    }
    printf("footprint %u%s\n", layout.cells, layout.cells > 40 ? " exceeds page" : "");
}

int knob_value(const zoibpatch_module *m, const zoib_type *type, const zoib_parameter *p,
               const char *text, uint32_t *value)
{
    zoibpatch_jack jack;
    if (zoibpatch_resolve(m ? &m->node : nullptr, type, p, &jack)) return 0;
    auto encode = [&](zoibpatch_unit unit, double n) {
        uint16_t raw;
        if (zoibpatch_encode(&jack, unit, n, &raw)) return false;
        *value = raw;
        return true;
    };
    for (unsigned i = 0; i < jack.choice_count; ++i)
        if (!strcasecmp(text, jack.choices[i])) return encode(ZOIBPATCH_CHOICE, i);
    const char *start = text + (*text == '-' || *text == '+');
    if (!*start || !strchr("0123456789.", *start)) return 0;
    char *end;
    errno = 0;
    double n = strtod(text, &end);
    if (errno || !isfinite(n) || end == text || !*end || strspn(start, "0123456789.") != (size_t)(end - start))
        return 0;
    for (unsigned i = 0; i < jack.unit_count; ++i) {
        auto &u = jack.units[i];
        if (u.suffix && !strcasecmp(end, u.suffix)) return encode(u.unit, n);
    }
    return 0;
}
