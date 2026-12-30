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

constexpr unsigned REPITCH_TYPE = ZOIB_CUSTOM_TYPE | 2u;
constexpr unsigned TRANSPORT_TYPE = ZOIB_CUSTOM_TYPE | 3u;
constexpr unsigned SYNC_LFO_TYPE = ZOIB_CUSTOM_TYPE | 4u;

const struct module_spec *known_spec(unsigned code)
{
    if (code < ZOIB_CUSTOM_TYPE) {
        return code < sizeof stock_specs / sizeof *stock_specs && stock_specs[code].name
            ? stock_specs + code : nullptr;
    }
    for (size_t i = 0; native_specs[i].code; ++i) {
        if (native_specs[i].code == code) {
            return &native_specs[i].spec;
        }
    }
    return nullptr;
}

const struct module_spec *module_spec(const struct zoib_type *type)
{
    const struct module_spec *s = known_spec(type->code);
    if (!s || strcmp(s->name, type->name.text) || s->count != type->count) {
        return nullptr;
    }
    for (unsigned i = 0; i < s->count; ++i) {
        const struct zoib_option *o = type->options + i;
        const struct option_spec *a = s->options + i;
        if (strcmp(o->name.text, a->name) || o->count != a->count) {
            return nullptr;
        }
        if (o->named) {
            if (o->count > sizeof o->choices / sizeof *o->choices) {
                return nullptr;
            }
            for (unsigned j = 0; j < o->count; ++j) {
                if (strcmp(o->choices[j].text, a->labels[j])) {
                    return nullptr;
                }
            }
        }
    }
    return s;
}

/* 5.41: module picker order at 0x10cdbac, names starting at 0x10cdbbc.
 * Zero is not a selectable colour. Policy belongs to the editor, not PATCHMID. */
const char *color_name(unsigned color)
{
    static const char *const names[] = { "panel", "blue", "green", "red", "yellow", "aqua",
        "magenta", "white", "orange", "lime", "surf", "sky", "purple", "pink", "peach", "mango" };
    return color <= (int)Color::Mango ? names[color] : nullptr;
}

Color class_color(const struct zoib_type *t)
{
    if (!module_spec(t)) {
        return Color::Panel;
    }
    switch (t->code) {
    case 1: case 2: case 54: case 55: return Color::White; /* physical I/O */
    case 3: case 9: case 11: case 63: case 66: return Color::Red; /* nonlinear */
    case 0: case 24: case 27: case 42: case 68: case 72: return Color::Green; /* filters */
    case 7: case 8: case 23: case 33: case 34: case 40: case 53: case 57:
    case 64: case 65: case 76: return Color::Orange; /* level and routing */
    case 13: case 26: case 30: case 43: case 75: case 83: case 106: return Color::Blue;
    case 25: case 67: case 74: case 78: case 79: case 80: return Color::Purple;
    case 5: case 6: case 29: case 41: case 69: case 70: case 71: case 73:
    case 107: case SYNC_LFO_TYPE: return Color::Aqua; /* modulation */
    case 4: case 37: case 49: case 82: case 84: case 85: case TRANSPORT_TYPE: return Color::Lime;
    case 14: case 28: case 38: case 58: case 59: case REPITCH_TYPE: return Color::Magenta;
    case 20: case 21: case 35: case 60: case 61: case 62: case 86: case 108:
    case 109: return Color::Sky; /* MIDI */
    case 56: case 81: return Color::Panel; /* visual UI */
    default: return Color::Yellow; /* controls and CV utilities */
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
enum class Curve {
    Raw, Tempo, Pitch, Cutoff, Filter, Lfo, LinearLfo, Time, LinearTime,
    Slew, Level, Shift, EqGain, Resonance, FilterQ, OdIn, FuzzIn,
    DriveOut, Tilt, DelayLine, Echo, HallDecay, HallLpf, Interval,
    Key, BasicScale, ExtendedScale
};

static Curve curve(uint16_t code, unsigned jack, const uint8_t opts[ZOIB_OPTIONS])
{
    switch (code) {
    case 0: return jack == 1 ? Curve::Cutoff : jack == 2 ? Curve::Resonance : Curve::Raw;
    case 5: return jack != 0 ? Curve::Raw : opts[3] == 2 ? Curve::LinearLfo : Curve::Lfo;
    case 6: return jack >= 2 && jack <= 8 && jack != 6 ? (opts[6] ? Curve::LinearTime : Curve::Time) : Curve::Raw;
    case 7: return jack == 2 ? Curve::Level : Curve::Raw;
    case 11: return jack == 1 ? Curve::OdIn : jack == 3 ? Curve::DriveOut : Curve::Raw;
    case 13: return jack == 1 ? Curve::DelayLine : Curve::Raw;
    case 14: return jack == 0 ? Curve::Pitch : Curve::Raw;
    case 19: return jack >= 1 && jack <= 3 ? Curve::Slew : Curve::Raw;
    case 24: return jack == 1 ? Curve::EqGain : jack == 2 ? Curve::Filter : jack == 3 ? Curve::FilterQ : Curve::Raw;
    case 28:
        if (jack == 2) return opts[1] ? Curve::ExtendedScale : Curve::BasicScale;
        return jack == 0 ? Curve::Interval : jack == 3 ? Curve::Key : Curve::Raw;
    case 43: case 75: return jack == 4 ? Curve::Echo : jack == 3 ? Curve::Level : jack == 6 ? Curve::Lfo : Curve::Raw;
    case 46: return jack == 1 ? Curve::Time : Curve::Raw; /* linear option affects incoming CV only */
    case 66: return jack == 1 ? Curve::FuzzIn : jack == 2 ? Curve::DriveOut : Curve::Raw;
    case 69: return jack == 2 ? Curve::Lfo : jack == 5 ? Curve::Level : jack == 7 ? Curve::Tilt : Curve::Raw;
    case 74: return jack == 2 ? Curve::HallDecay : jack == 6 ? Curve::Tilt : jack == 7 ? Curve::HallLpf : Curve::Raw;
    case REPITCH_TYPE: return jack == 1 ? Curve::Shift : Curve::Raw;
    case TRANSPORT_TYPE: return jack == 0 ? Curve::Tempo : Curve::Raw;
    default: return Curve::Raw;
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

static unsigned choices(Curve c, const char *const **names)
{
    if (c == Curve::Key) {
        *names = keys;
        return sizeof keys / sizeof *keys;
    }
    *names = scales;
    return c == Curve::BasicScale ? 5 : c == Curve::ExtendedScale ? sizeof scales / sizeof *scales : 0;
}

static const char *units(Curve c)
{
    switch (c) {
    case Curve::Tempo: return "BPM(20..300)";
    case Curve::Pitch: case Curve::Cutoff: case Curve::Filter: return "Hz|kHz|midi";
    case Curve::Lfo: case Curve::LinearLfo: return "Hz|BPM|ms|s";
    case Curve::HallLpf: return "Hz|kHz";
    case Curve::Time: case Curve::LinearTime: case Curve::Slew: case Curve::DelayLine:
    case Curve::Echo: case Curve::HallDecay: return "ms|s";
    case Curve::Level: case Curve::EqGain: case Curve::OdIn: case Curve::FuzzIn:
    case Curve::DriveOut: case Curve::Tilt: return "dB";
    case Curve::Shift: case Curve::Interval: return "st|cent";
    case Curve::Resonance: case Curve::FilterQ: return "Q";
    default: return "";
    }
}

unsigned preview(const struct module_spec *s, const struct zoib_edit *edit, int print)
{
    uint8_t opts[ZOIB_OPTIONS] = {};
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
                Curve c = curve(edit->code, j->index, opts);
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

static int receiver(const struct zoib_node *m, const struct zoib_type *type, const struct zoib_parameter *p)
{
    const struct module_spec *s = type ? module_spec(type) : nullptr;
    if (!m || !s) return 0;
    for (unsigned k = 0; k < s->count; ++k)
        if (m->options[k] >= s->options[k].count) return 0;
    for (const struct port_spec *j = s->ports; j->name; ++j)
        if (j->index == p->address.first.jack && j->input && !j->audio &&
            !strcmp(j->name, p->jack.text) && enabled(j, m->options)) return 1;
    return 0;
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

static double inverse(Curve c, const struct zoib_node *m, double v, const char *unit)
{
    if (!strcasecmp(unit, "cv")) return v;
    if (!strcmp(unit, "%")) return v / 100;
    switch (c) {
    case Curve::Tempo:
        if (!strcasecmp(unit, "bpm") && v >= 20 && v <= 300 && trunc(v) == v)
            return log1p(v / 60) / log(41);
        break;
    case Curve::Pitch: case Curve::Cutoff: case Curve::Filter:
        if (!strcasecmp(unit, "khz")) v *= 1000;
        else if (!strcasecmp(unit, "midi")) v = 27.5 * exp2((v - 21) / 12);
        else if (strcasecmp(unit, "hz")) break;
        if (v >= 27.5 && v <= (c == Curve::Cutoff ? 8000 : c == Curve::Filter ? 23800 : 23999))
            return log2(v / 27.5) / 10;
        break;
    case Curve::Lfo: case Curve::LinearLfo:
        if (!strcasecmp(unit, "bpm")) v /= 60;
        else if (!strcasecmp(unit, "ms") && v > 0) v = 1000 / v;
        else if (!strcasecmp(unit, "s") && v > 0) v = 1 / v;
        else if (strcasecmp(unit, "hz")) break;
        if (v >= 0 && v <= 40) return c == Curve::Lfo ? log1p(v) / log(41) : v / 40;
        break;
    case Curve::HallLpf:
        if (!strcasecmp(unit, "khz")) v *= 1000;
        else if (strcasecmp(unit, "hz")) break;
        return (v - 1700) / 3000;
    case Curve::Slew: case Curve::Time: case Curve::LinearTime: case Curve::DelayLine:
    case Curve::Echo: case Curve::HallDecay:
        if (!strcasecmp(unit, "ms")) v /= 1000;
        else if (strcasecmp(unit, "s")) break;
        if (c == Curve::DelayLine) return delay_line(v, m->options[0]);
        if (c == Curve::Echo) return (v - 0.0625) / 1.9375;
        if (c == Curve::HallDecay) return hall_decay(v);
        if (v == 0) return 0;
        if (v > 60 || v < (c == Curve::Slew ? 0.01 : 1.0 / 750)) break;
        if (c == Curve::Slew) return fmax(1.0 / 65536, log(v * 100) / log(6000));
        if (c == Curve::LinearTime) return (v * 750 - 1) / 44999;
        return log(v * 750) / log(45000);
    case Curve::Level: case Curve::EqGain: case Curve::OdIn: case Curve::FuzzIn:
    case Curve::DriveOut: case Curve::Tilt:
        if (strcasecmp(unit, "db")) break;
        if (c == Curve::OdIn) return v / 32;
        if (c == Curve::FuzzIn) return v / 40;
        if (c == Curve::EqGain) return (v + 40) / 80;
        if (c == Curve::Tilt) return (v + 8) / 16;
        /* OD and fuzz display 20 ln(x), not the VCA's 20 log10(x). */
        if (v <= 0) return c == Curve::DriveOut ? exp(v / 20) : pow(10, v / 20);
        break;
    case Curve::Shift: case Curve::Interval:
        if (!strcasecmp(unit, "cent")) v /= 100;
        else if (strcasecmp(unit, "st")) break;
        return v / 120 + (c == Curve::Shift ? 0.5 : 0);
    case Curve::Resonance: case Curve::FilterQ:
        if (!strcasecmp(unit, "q") && v > 0) return log(c == Curve::Resonance ? v : v * 10) / log(1000);
        break;
    case Curve::Raw: case Curve::Key: case Curve::BasicScale: case Curve::ExtendedScale: break;
    }
    return NAN;
}

int knob_value(const struct zoib_node *m, const struct zoib_type *type, const struct zoib_parameter *p,
               const char *text, uint32_t *value)
{
    if (!receiver(m, type, p)) m = nullptr;
    Curve c = m ? curve(m->code, p->address.first.jack, m->options) : Curve::Raw;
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
