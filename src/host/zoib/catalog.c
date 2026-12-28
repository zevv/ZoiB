/* Host-only interpretation of the pedal's types and base knobs. */
#include "catalog.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const struct module_spec stock_specs[] = {
#include "stock.inc"
};

static const struct {
    uint16_t code;
    struct module_spec spec;
} native_specs[] = {
#include "native.inc"
    {0}, /* also permits builds without portable modules */
};

enum {
    REPITCH_TYPE = ZOIB_CUSTOM_TYPE | 2u,
    TRANSPORT_TYPE = ZOIB_CUSTOM_TYPE | 3u,
    SYNC_LFO_TYPE = ZOIB_CUSTOM_TYPE | 4u,
};

const struct module_spec *known_spec(unsigned code)
{
    if (code < ZOIB_CUSTOM_TYPE) {
        return code < sizeof stock_specs / sizeof *stock_specs && stock_specs[code].name
            ? stock_specs + code : NULL;
    }
    for (size_t i = 0; native_specs[i].code; ++i) {
        if (native_specs[i].code == code) {
            return &native_specs[i].spec;
        }
    }
    return NULL;
}

const struct module_spec *module_spec(const struct zoib_type *type)
{
    const struct module_spec *s = known_spec(type->code);
    if (!s || strcmp(s->name, type->name.text) || s->count != type->count) {
        return NULL;
    }
    for (unsigned i = 0; i < s->count; ++i) {
        const struct zoib_option *o = type->options + i;
        const struct option_spec *a = s->options + i;
        if (strcmp(o->name.text, a->name) || o->count != a->count) {
            return NULL;
        }
        if (o->named) {
            if (o->count > sizeof o->choices / sizeof *o->choices) {
                return NULL;
            }
            for (unsigned j = 0; j < o->count; ++j) {
                if (strcmp(o->choices[j].text, a->labels[j])) {
                    return NULL;
                }
            }
        }
    }
    return s;
}

/* 5.41: module picker order at 0x10cdbac, names starting at 0x10cdbbc.
 * Zero is not a selectable colour. Policy belongs to the editor, not PATCH. */
enum color { PANEL, BLUE, GREEN, RED, YELLOW, AQUA, MAGENTA, WHITE, ORANGE,
             LIME, SURF, SKY, PURPLE, PINK, PEACH, MANGO };

const char *color_name(unsigned color)
{
    static const char *const names[] = { "panel", "blue", "green", "red", "yellow", "aqua",
        "magenta", "white", "orange", "lime", "surf", "sky", "purple", "pink", "peach", "mango" };
    return color <= MANGO ? names[color] : NULL;
}

unsigned class_color(const struct zoib_type *t)
{
    if (!module_spec(t)) {
        return PANEL;
    }
    switch (t->code) {
    case 1: case 2: case 54: case 55: return WHITE; /* physical I/O */
    case 3: case 9: case 11: case 63: case 66: return RED; /* nonlinear */
    case 0: case 24: case 27: case 42: case 68: case 72: return GREEN; /* filters */
    case 7: case 8: case 23: case 33: case 34: case 40: case 53: case 57:
    case 64: case 65: case 76: return ORANGE; /* level and routing */
    case 13: case 26: case 30: case 43: case 75: case 83: case 106: return BLUE;
    case 25: case 67: case 74: case 78: case 79: case 80: return PURPLE;
    case 5: case 6: case 29: case 41: case 69: case 70: case 71: case 73:
    case 107: case SYNC_LFO_TYPE: return AQUA; /* modulation */
    case 4: case 37: case 49: case 82: case 84: case 85: case TRANSPORT_TYPE: return LIME;
    case 14: case 28: case 38: case 58: case 59: case REPITCH_TYPE: return MAGENTA;
    case 20: case 21: case 35: case 60: case 61: case 62: case 86: case 108:
    case 109: return SKY; /* MIDI */
    case 56: case 81: return PANEL; /* visual UI */
    default: return YELLOW; /* controls and CV utilities */
    }
}

static int enabled(const struct port_spec *j, const uint8_t opts[ZOIB_OPTIONS])
{
    for (unsigned i = 0; i < ZOIB_OPTIONS; ++i)
        if (j->when[i] && (opts[i] >= 64 || !(j->when[i] >> opts[i] & 1))) return 0;
    return 1;
}

/* File jack numbers, not ordinal positions in the currently visible list.
 * Never borrow a transfer function just because two labels look alike. */
enum curve { RAW, TEMPO, PITCH, CUTOFF, FILTER, LFO, LINEAR_LFO, TIME, LINEAR_TIME,
             SLEW, LEVEL, SHIFT, EQ_GAIN, RESONANCE, FILTER_Q, OD_IN, FUZZ_IN,
             DRIVE_OUT, TILT, DELAY_LINE, ECHO, HALL_DECAY, HALL_LPF, INTERVAL,
             KEY, BASIC_SCALE, EXTENDED_SCALE };

static enum curve curve(uint16_t code, unsigned jack, const uint8_t opts[ZOIB_OPTIONS])
{
    switch (code) {
    case 0: return jack == 1 ? CUTOFF : jack == 2 ? RESONANCE : RAW;
    case 5: return jack != 0 ? RAW : opts[3] == 2 ? LINEAR_LFO : LFO;
    case 6: return jack >= 2 && jack <= 8 && jack != 6 ? (opts[6] ? LINEAR_TIME : TIME) : RAW;
    case 7: return jack == 2 ? LEVEL : RAW;
    case 11: return jack == 1 ? OD_IN : jack == 3 ? DRIVE_OUT : RAW;
    case 13: return jack == 1 ? DELAY_LINE : RAW;
    case 14: return jack == 0 ? PITCH : RAW;
    case 19: return jack >= 1 && jack <= 3 ? SLEW : RAW;
    case 24: return jack == 1 ? EQ_GAIN : jack == 2 ? FILTER : jack == 3 ? FILTER_Q : RAW;
    case 28:
        if (jack == 2) return opts[1] ? EXTENDED_SCALE : BASIC_SCALE;
        return jack == 0 ? INTERVAL : jack == 3 ? KEY : RAW;
    case 43: case 75: return jack == 4 ? ECHO : jack == 3 ? LEVEL : jack == 6 ? LFO : RAW;
    case 46: return jack == 1 ? TIME : RAW; /* linear option affects incoming CV only */
    case 66: return jack == 1 ? FUZZ_IN : jack == 2 ? DRIVE_OUT : RAW;
    case 69: return jack == 2 ? LFO : jack == 5 ? LEVEL : jack == 7 ? TILT : RAW;
    case 74: return jack == 2 ? HALL_DECAY : jack == 6 ? TILT : jack == 7 ? HALL_LPF : RAW;
    case REPITCH_TYPE: return jack == 1 ? SHIFT : RAW;
    case TRANSPORT_TYPE: return jack == 0 ? TEMPO : RAW;
    default: return RAW;
    }
}

/* 5.41 0x59dac, 0x59e44, 0x1078258. Expand M/m before folding case. */
static const char *const keys[] = { "A", "A#", "B", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#" };
static const char *const scales[] = {
    "chromatic", "major", "natural-minor", "harmonic-minor", "melodic-minor",
    "harmonic-major", "dorian", "phrygian", "lydian", "mixolydian", "locrian", "major-locrian",
    "ahava-raba", "akebono", "bhairav", "marwa", "purvi", "todi", "pelog", "ukrainian", "romani",
    "hungarian-major", "hungarian-minor", "persian", "neapolitan-major", "neapolitan-minor",
    "h-dim", "w-h-dim", "h-w-dim", "istrian", "prometheus", "harmonics", "tritone", "2semi-tri",
    "wholetone", "major-pentatonic", "minor-pentatonic", "hirajoshi1", "hirajoshi2", "hirajoshi3",
    "hirajoshi4", "hirajoshi5", "insen", "fourth", "dim-fifth", "perfect-fifth", "aug-fifth", "octave"
};

static unsigned choices(enum curve c, const char *const **names)
{
    if (c == KEY) {
        *names = keys;
        return sizeof keys / sizeof *keys;
    }
    *names = scales;
    return c == BASIC_SCALE ? 5 : c == EXTENDED_SCALE ? sizeof scales / sizeof *scales : 0;
}

static const char *units(enum curve c)
{
    switch (c) {
    case TEMPO: return "BPM(20..300)";
    case PITCH: case CUTOFF: case FILTER: return "Hz|kHz|midi";
    case LFO: case LINEAR_LFO: return "Hz|BPM|ms|s";
    case HALL_LPF: return "Hz|kHz";
    case TIME: case LINEAR_TIME: case SLEW: case DELAY_LINE: case ECHO: case HALL_DECAY: return "ms|s";
    case LEVEL: case EQ_GAIN: case OD_IN: case FUZZ_IN: case DRIVE_OUT: case TILT: return "dB";
    case SHIFT: case INTERVAL: return "st|cent";
    case RESONANCE: case FILTER_Q: return "Q";
    default: return "";
    }
}

unsigned preview(const struct module_spec *s, const struct zoib_edit *edit, int print)
{
    uint8_t opts[ZOIB_OPTIONS] = {0};
    for (unsigned i = 0; i < s->count; ++i) {
        const struct option_spec *o = s->options + i;
        opts[i] = edit->mask & (1u << i) ? edit->options[i] : o->initial;
        if (print) {
            printf("option %u ", i);
            print_label(o->name);
            printf(" default %u selected %u ", o->initial, opts[i]);
            print_label(o->labels[opts[i]]);
            putchar('\n');
        }
    }
    unsigned cells = 0;
    for (const struct port_spec *j = s->ports; j->name; ++j) {
        if (!enabled(j, opts)) continue;
        if (print) {
            printf("jack %u %s %s ", j->index, j->audio ? "audio" : "cv", j->input ? "in" : "out");
            print_label(j->name);
            printf(" cell +%u", cells);
            if (j->input && !j->audio) {
                enum curve c = curve(edit->code, j->index, opts);
                const char *extra = units(c);
                printf(" default %u raw|cv|%%%s%s", j->knob, *extra ? "|" : "", extra);
                const char *const *labels;
                unsigned n = choices(c, &labels);
                for (unsigned i = 0; i < n; ++i) printf("|%s", labels[i]);
            }
            putchar('\n');
        }
        ++cells;
    }
    if (!cells) cells = 1;
    if (print) printf("footprint %u%s\n", cells, cells > 40 ? " exceeds page" : "");
    return cells;
}

static const struct zoib_node *receiver(const struct editor *e, const struct zoib_parameter *p)
{
    const struct topology *g = &e->graph;
    struct zoib_port a = p->address.first;
    for (size_t i = 0; i < g->count; ++i) {
        const struct zoib_node *m = g->nodes + i;
        if (m->page != a.page || m->key != a.key) continue;
        const struct module_spec *s = NULL;
        for (size_t t = 0; t < e->type_count; ++t)
            if (e->types[t].code == m->code) s = module_spec(e->types + t);
        if (!s) return NULL;
        for (unsigned k = 0; k < s->count; ++k)
            if (m->options[k] >= s->options[k].count) return NULL;
        for (const struct port_spec *j = s->ports; j->name; ++j)
            if (j->index == a.jack && j->input && !j->audio && !strcmp(j->name, p->jack.text) && enabled(j, m->options))
                return m;
    }
    return NULL;
}

/* 5.41 0x4689a..0x469e6: exponential base even for linear CV. The read
 * head is quantized down to whole samples, with 65 samples reserved. */
static double delay_line(double seconds, unsigned range)
{
    static const unsigned samples[] = { 4800, 48000, 96000, 192000, 384000, 768000 };
    if (range >= sizeof samples / sizeof *samples) return NAN;
    double n = seconds * 48000, size = samples[range];
    if (n == 0) return 0;
    if (n < 1 || n > size - 65) return NAN;
    return log(round(n) + 0.5) / log(size);
}

/* Hall formatter 0x68710: -0.7/ln(gain), piecewise integer map at
 * 0x111de2c. Full feedback is not a finite decay. */
static double hall_decay(double seconds)
{
    if (seconds == 0) return 0;
    if (seconds < -0.7 / log(3.0 / 65535) || seconds > -0.7 / log(65534.0 / 65535)) return NAN;
    double gain = exp(-0.7 / seconds) * 65535;
    double knob = gain < 49151 ? gain * 13107 / 49151
                              : 13107 + ceil((round(gain) - 49151) * 52428 / 16384);
    return knob / 65536;
}

static double inverse(enum curve c, const struct zoib_node *m, double v, const char *unit)
{
    if (!strcasecmp(unit, "cv")) return v;
    if (!strcmp(unit, "%")) return v / 100;
    switch (c) {
    case TEMPO:
        if (!strcasecmp(unit, "bpm") && v >= 20 && v <= 300 && trunc(v) == v)
            return log1p(v / 60) / log(41);
        break;
    case PITCH: case CUTOFF: case FILTER:
        if (!strcasecmp(unit, "khz")) v *= 1000;
        else if (!strcasecmp(unit, "midi")) v = 27.5 * exp2((v - 21) / 12);
        else if (strcasecmp(unit, "hz")) break;
        if (v >= 27.5 && v <= (c == CUTOFF ? 8000 : c == FILTER ? 23800 : 23999))
            return log2(v / 27.5) / 10;
        break;
    case LFO: case LINEAR_LFO:
        if (!strcasecmp(unit, "bpm")) v /= 60;
        else if (!strcasecmp(unit, "ms") && v > 0) v = 1000 / v;
        else if (!strcasecmp(unit, "s") && v > 0) v = 1 / v;
        else if (strcasecmp(unit, "hz")) break;
        if (v >= 0 && v <= 40) return c == LFO ? log1p(v) / log(41) : v / 40;
        break;
    case HALL_LPF:
        if (!strcasecmp(unit, "khz")) v *= 1000;
        else if (strcasecmp(unit, "hz")) break;
        return (v - 1700) / 3000;
    case SLEW: case TIME: case LINEAR_TIME: case DELAY_LINE: case ECHO: case HALL_DECAY:
        if (!strcasecmp(unit, "ms")) v /= 1000;
        else if (strcasecmp(unit, "s")) break;
        if (c == DELAY_LINE) return delay_line(v, m->options[0]);
        if (c == ECHO) return (v - 0.0625) / 1.9375;
        if (c == HALL_DECAY) return hall_decay(v);
        if (v == 0) return 0;
        if (v > 60 || v < (c == SLEW ? 0.01 : 1.0 / 750)) break;
        if (c == SLEW) return fmax(1.0 / 65536, log(v * 100) / log(6000));
        if (c == LINEAR_TIME) return (v * 750 - 1) / 44999;
        return log(v * 750) / log(45000);
    case LEVEL: case EQ_GAIN: case OD_IN: case FUZZ_IN: case DRIVE_OUT: case TILT:
        if (strcasecmp(unit, "db")) break;
        if (c == OD_IN) return v / 32;
        if (c == FUZZ_IN) return v / 40;
        if (c == EQ_GAIN) return (v + 40) / 80;
        if (c == TILT) return (v + 8) / 16;
        /* OD and fuzz display 20 ln(x), not the VCA's 20 log10(x). */
        if (v <= 0) return c == DRIVE_OUT ? exp(v / 20) : pow(10, v / 20);
        break;
    case SHIFT: case INTERVAL:
        if (!strcasecmp(unit, "cent")) v /= 100;
        else if (strcasecmp(unit, "st")) break;
        return v / 120 + (c == SHIFT ? 0.5 : 0);
    case RESONANCE: case FILTER_Q:
        if (!strcasecmp(unit, "q") && v > 0) return log(c == RESONANCE ? v : v * 10) / log(1000);
        break;
    case RAW: case KEY: case BASIC_SCALE: case EXTENDED_SCALE: break;
    }
    return NAN;
}

int knob_value(const struct editor *e, const struct zoib_parameter *p, const char *text, uint32_t *value)
{
    const struct zoib_node *m = receiver(e, p);
    enum curve c = m ? curve(m->code, p->address.first.jack, m->options) : RAW;
    const char *const *labels;
    unsigned count = choices(c, &labels);
    for (unsigned i = 0; i < count; ++i) {
        if (!strcasecmp(text, labels[i])) {
            *value = (uint32_t)round(i * 65535.0 / (count - 1));
            return 1;
        }
    }
    const char *start = text + (*text == '-' || *text == '+');
    if (!*start || !strchr("0123456789.", *start)) return 0;
    char *end;
    errno = 0;
    double n = strtod(text, &end);
    if (errno || !isfinite(n) || end == text || !*end || strspn(start, "0123456789.") != (size_t)(end - start))
        return 0;
    double x = inverse(c, m, n, end);
    if (!(x >= 0 && x <= 1)) return 0;
    *value = (uint32_t)fmin(65535, round(65536 * x));
    return 1;
}
