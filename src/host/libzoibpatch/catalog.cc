/* Host interpretation of module types, independent of the command language. */
#include "zoibpatch.h"
#include "../../firmware/include/zfid.h"
#include <array>
#include <math.h>
#include <span>
#include <string.h>

namespace {
struct port_spec {
    const char *name;
    uint8_t index, input, audio;
    uint16_t knob;
    uint64_t when[ZOIB_OPTIONS]; // zero: independent, otherwise allowed values
};
struct module_spec {
    const char *name;
    unsigned count;
    zoibpatch_option options[ZOIB_OPTIONS];
    const port_spec *ports;
    const char *help;
};

const module_spec stock[] = {
#include "stock.inc"
};
const struct { uint16_t code; module_spec spec; } native[] = {
#include "native.inc"
    {0}
};

zoibpatch_group group(uint16_t code)
{
    switch (code) {
    case 1: case 2: case 54: case 55: return ZOIBPATCH_IO;
    case 3: case 9: case 11: case 63: case 66: return ZOIBPATCH_NONLINEAR;
    case 0: case 24: case 27: case 42: case 68: case 72: return ZOIBPATCH_FILTER;
    case 7: case 8: case 23: case 33: case 34: case 40: case 53: case 57:
    case 64: case 65: case 76: return ZOIBPATCH_ROUTING;
    case 13: case 26: case 30: case 43: case 75: case 83: case 106: return ZOIBPATCH_DELAY;
    case 25: case 67: case 74: case 78: case 79: case 80: return ZOIBPATCH_REVERB;
    case 5: case 6: case 29: case 41: case 69: case 70: case 71: case 73:
    case 107: case ZOIB_CUSTOM_TYPE | (unsigned)Fid::SyncLfo: return ZOIBPATCH_MODULATION;
    case 4: case 37: case 49: case 82: case 84: case 85:
    case ZOIB_CUSTOM_TYPE | (unsigned)Fid::Transport: return ZOIBPATCH_CLOCK;
    case 14: case 28: case 38: case 58: case 59:
    case ZOIB_CUSTOM_TYPE | (unsigned)Fid::Repitch: return ZOIBPATCH_PITCH;
    case 20: case 21: case 35: case 60: case 61: case 62: case 86: case 108:
    case 109: return ZOIBPATCH_MIDI_IO;
    case 56: case 81: return ZOIBPATCH_DISPLAY;
    default: return ZOIBPATCH_CONTROL;
    }
}

// Stock IDs have holes, native IDs don't follow build order.
struct catalogue {
    zoibpatch_type types[std::size(stock) + std::size(native)]{};
    const module_spec *specs[2 * ZOIB_CUSTOM_TYPE]{};
    size_t count = 0;
    catalogue() {
        for (size_t i = 0; i < std::size(stock); ++i) if (stock[i].name) specs[i] = &stock[i];
        for (auto &t : native) if (t.code) specs[t.code] = &t.spec;
        for (uint16_t i = 0; i < std::size(specs); ++i) {
            if (auto *s = specs[i]) types[count++] = {i, s->name, s->help, s->count, s->options, group(i)};
        }
    }
};
const catalogue reference;

bool enabled(const port_spec &j, const uint8_t *opts)
{
    for (unsigned i = 0; i < ZOIB_OPTIONS; ++i)
        if (j.when[i] && (opts[i] >= 64 || !(j.when[i] >> opts[i] & 1))) return false;
    return true;
}

/* File jack numbers, not ordinal positions in the currently visible list.
 * Never borrow a transfer function just because two labels look alike. */
enum class Curve {
    Raw, Tempo, Pitch, Cutoff, Filter, Lfo, LinearLfo, Time, LinearTime,
    Slew, Level, Shift, EqGain, Resonance, FilterQ, OdIn, FuzzIn,
    DriveOut, Tilt, DelayLine, Echo, HallDecay, HallLpf, Interval,
    Key, BasicScale, ExtendedScale, Count
};
} // namespace

struct zoibpatch_scale {
    Curve curve;
    unsigned range;
};

namespace {

Curve curve(uint16_t code, unsigned jack, const uint8_t *opts)
{
    using enum Curve;
    switch (code) {
    case 0: return jack == 1 ? Cutoff : jack == 2 ? Resonance : Raw;
    case 5: return jack != 0 ? Raw : opts[3] == 2 ? LinearLfo : Lfo;
    case 6: return jack >= 2 && jack <= 8 && jack != 6 ? (opts[6] ? LinearTime : Time) : Raw;
    case 7: return jack == 2 ? Level : Raw;
    case 11: return jack == 1 ? OdIn : jack == 3 ? DriveOut : Raw;
    case 13: return jack == 1 ? DelayLine : Raw;
    case 14: return jack == 0 ? Pitch : Raw;
    case 19: return jack >= 1 && jack <= 3 ? Slew : Raw;
    case 24: return jack == 1 ? EqGain : jack == 2 ? Filter : jack == 3 ? FilterQ : Raw;
    case 28:
        if (jack == 2) return opts[1] ? ExtendedScale : BasicScale;
        return jack == 0 ? Interval : jack == 3 ? Key : Raw;
    case 43: case 75: return jack == 4 ? Echo : jack == 3 ? Level : jack == 6 ? Lfo : Raw;
    case 46: return jack == 1 ? Time : Raw; // linear option affects incoming CV only
    case 66: return jack == 1 ? FuzzIn : jack == 2 ? DriveOut : Raw;
    case 69: return jack == 2 ? Lfo : jack == 5 ? Level : jack == 7 ? Tilt : Raw;
    case 74: return jack == 2 ? HallDecay : jack == 6 ? Tilt : jack == 7 ? HallLpf : Raw;
    case ZOIB_CUSTOM_TYPE | (unsigned)Fid::Repitch: return jack == 1 ? Shift : Raw;
    case ZOIB_CUSTOM_TYPE | (unsigned)Fid::Transport: return jack == 0 ? Tempo : Raw;
    default: return Raw;
    }
}

// 5.41 0x59dac, 0x59e44, 0x1078258.
const char *const keys[] = { "A", "A#", "B", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#" };
const char *const scales[] = {
    "chromatic", "major", "natural-minor", "harmonic-minor", "melodic-minor",
    "harmonic-major", "dorian", "phrygian", "lydian", "mixolydian", "locrian", "major-locrian",
    "ahava-raba", "akebono", "bhairav", "marwa", "purvi", "todi", "pelog", "ukrainian", "romani",
    "hungarian-major", "hungarian-minor", "persian", "neapolitan-major", "neapolitan-minor",
    "h-dim", "w-h-dim", "h-w-dim", "istrian", "prometheus", "harmonics", "tritone", "2semi-tri",
    "wholetone", "major-pentatonic", "minor-pentatonic", "hirajoshi1", "hirajoshi2", "hirajoshi3",
    "hirajoshi4", "hirajoshi5", "insen", "fourth", "dim-fifth", "perfect-fifth", "aug-fifth", "octave"
};

constexpr zoibpatch_unit_spec names[] = {
    {ZOIBPATCH_CV, "cv"}, {ZOIBPATCH_PERCENT, "%"}, {ZOIBPATCH_HZ, "Hz"},
    {ZOIBPATCH_KHZ, "kHz"}, {ZOIBPATCH_MIDI, "midi"}, {ZOIBPATCH_BPM, "BPM"},
    {ZOIBPATCH_MS, "ms"}, {ZOIBPATCH_SECONDS, "s"}, {ZOIBPATCH_DB, "dB"},
    {ZOIBPATCH_Q, "Q"}, {ZOIBPATCH_SEMITONES, "st"}, {ZOIBPATCH_CENTS, "cent"},
    {ZOIBPATCH_CHOICE, nullptr}
};
template<zoibpatch_unit... extra>
constexpr zoibpatch_unit_spec units[] = {names[ZOIBPATCH_CV], names[ZOIBPATCH_PERCENT], names[extra]...};
constexpr zoibpatch_unit_spec tempo[] = {names[ZOIBPATCH_CV], names[ZOIBPATCH_PERCENT],
                                        {ZOIBPATCH_BPM, "BPM", "(20..300)"}};

std::span<const zoibpatch_unit_spec> describe(Curve c, zoibpatch_jack &j)
{
    using enum Curve;
    switch (c) {
    case Tempo: return tempo;
    case Pitch: case Cutoff: case Filter: return units<ZOIBPATCH_HZ, ZOIBPATCH_KHZ, ZOIBPATCH_MIDI>;
    case Lfo: case LinearLfo: return units<ZOIBPATCH_HZ, ZOIBPATCH_BPM, ZOIBPATCH_MS, ZOIBPATCH_SECONDS>;
    case HallLpf: return units<ZOIBPATCH_HZ, ZOIBPATCH_KHZ>;
    case Time: case LinearTime: case Slew: case DelayLine: case Echo: case HallDecay:
        return units<ZOIBPATCH_MS, ZOIBPATCH_SECONDS>;
    case Level: case EqGain: case OdIn: case FuzzIn: case DriveOut: case Tilt: return units<ZOIBPATCH_DB>;
    case Shift: case Interval: return units<ZOIBPATCH_SEMITONES, ZOIBPATCH_CENTS>;
    case Resonance: case FilterQ: return units<ZOIBPATCH_Q>;
    case Key: case BasicScale: case ExtendedScale:
        j.choices = c == Key ? keys : scales;
        j.choice_count = c == Key ? std::size(keys) : c == BasicScale ? 5 : std::size(scales);
        return units<ZOIBPATCH_CHOICE>;
    default: return units<>;
    }
}

/* 5.41 0x4689a..0x469e6: exponential base even for linear CV. The read
 * head is quantized down to whole samples, with 65 samples reserved. */
constexpr unsigned samples[] = {4800, 48000, 96000, 192000, 384000, 768000};

// Hall formatter 0x68710: -0.7/ln(gain), piecewise map at 0x111de2c.
double hall_decay(double seconds)
{
    if (seconds == 0) return 0;
    if (seconds < -0.7 / log(3.0 / 65535) || seconds > -0.7 / log(65534.0 / 65535)) return NAN;
    double gain = exp(-0.7 / seconds) * 65535;
    double knob = gain < 49151 ? gain * 13107 / 49151
                              : 13107 + ceil((round(gain) - 49151) * 52428 / 16384);
    return knob / 65536;
}

// Normalize the base knob, not incoming CV.
double inverse(Curve c, unsigned range, double v, zoibpatch_unit unit)
{
    using enum Curve;
    if (unit == ZOIBPATCH_CV) return v;
    if (unit == ZOIBPATCH_PERCENT) return v / 100;
    if (unit == ZOIBPATCH_KHZ) v *= 1000;
    if (unit == ZOIBPATCH_MS && c != Lfo && c != LinearLfo) v /= 1000;
    if (unit == ZOIBPATCH_CENTS) v /= 100;
    switch (c) {
    case Tempo: return v >= 20 && v <= 300 && trunc(v) == v ? log1p(v / 60) / log(41) : NAN;
    case Pitch: case Cutoff: case Filter:
        if (unit == ZOIBPATCH_MIDI) v = 27.5 * exp2((v - 21) / 12);
        if (v >= 27.5 && v <= (c == Cutoff ? 8000 : c == Filter ? 23800 : 23999)) return log2(v / 27.5) / 10;
        break;
    case Lfo: case LinearLfo:
        if (unit == ZOIBPATCH_BPM) v /= 60;
        if (unit == ZOIBPATCH_MS || unit == ZOIBPATCH_SECONDS) {
            if (v <= 0) return NAN;
            v = (unit == ZOIBPATCH_MS ? 1000 : 1) / v;
        }
        if (v >= 0 && v <= 40) return c == Lfo ? log1p(v) / log(41) : v / 40;
        break;
    case HallLpf: return (v - 1700) / 3000;
    case DelayLine:
        if (range >= std::size(samples)) return NAN;
        if (v == 0) return 0;
        v *= 48000;
        if (v >= 1 && v <= samples[range] - 65) return log(round(v) + 0.5) / log(samples[range]);
        break;
    case Echo: return (v - 0.0625) / 1.9375;
    case HallDecay: return hall_decay(v);
    case Slew: case Time: case LinearTime:
        if (v == 0) return 0;
        if (v > 60 || v < (c == Slew ? 0.01 : 1.0 / 750)) break;
        if (c == Slew) return fmax(1.0 / 65536, log(v * 100) / log(6000));
        if (c == LinearTime) return (v * 750 - 1) / 44999;
        return log(v * 750) / log(45000);
    case OdIn: return v / 32;
    case FuzzIn: return v / 40;
    case EqGain: return (v + 40) / 80;
    case Tilt: return (v + 8) / 16;
    // OD and fuzz display 20 ln(x), not the VCA's 20 log10(x).
    case DriveOut: case Level: return v > 0 ? NAN : c == DriveOut ? exp(v / 20) : pow(10, v / 20);
    case Shift: case Interval: return v / 120 + (c == Shift ? 0.5 : 0);
    case Resonance: case FilterQ: return v > 0 ? log(c == Resonance ? v : v * 10) / log(1000) : NAN;
    default: break;
    }
    return NAN;
}

// The delay range is the only setting needed after resolving the curve.
constexpr auto mappings = [] {
    std::array<zoibpatch_scale, (unsigned)Curve::Count + std::size(samples)> table{};
    for (unsigned i = 0; i < (unsigned)Curve::Count; ++i) table[i] = {(Curve)i, 0};
    for (unsigned i = 0; i < std::size(samples); ++i) table[(unsigned)Curve::Count + i] = {Curve::DelayLine, i};
    return table;
}();

zoibpatch_jack descriptor(const port_spec &p, Curve c, unsigned range)
{
    zoibpatch_jack j{p.name, p.index, p.input, p.audio, p.knob};
    if (j.input && !j.audio) {
        if (c == Curve::DelayLine && range >= std::size(samples)) c = Curve::Raw;
        j.scale = &mappings[c == Curve::DelayLine ? (unsigned)Curve::Count + range : (unsigned)c];
        auto list = describe(c, j);
        j.units = list.data();
        j.unit_count = list.size();
    }
    return j;
}
} // namespace

const zoibpatch_type *zoibpatch_catalogue(size_t *count)
{
    if (!count) return nullptr;
    *count = reference.count;
    return reference.types;
}

const zoibpatch_type *zoibpatch_match(const zoib_type *type)
{
    if (!type) return nullptr;
    for (auto &s : std::span(reference.types, reference.count)) {
        if (s.code != type->code) continue;
        if (strcmp(s.name, type->name.text) || s.count != type->count) return nullptr;
        for (unsigned i = 0; i < s.count; ++i) {
            auto &o = type->options[i];
            auto &a = s.options[i];
            if (strcmp(o.name.text, a.name) || o.count != a.count) return nullptr;
            if (!o.named) continue;
            if (o.count > std::size(o.choices)) return nullptr;
            for (unsigned j = 0; j < o.count; ++j)
                if (strcmp(o.choices[j].text, a.labels[j])) return nullptr;
        }
        return &s;
    }
    return nullptr;
}

zoib_result zoibpatch_preview(const zoibpatch_type *type, const uint8_t *options, zoibpatch_layout *out)
{
    if (!type || !out || type->code >= std::size(reference.specs)) return ZOIB_EINVAL;
    auto *s = reference.specs[type->code];
    if (!s || type->options != s->options) return ZOIB_EINVAL;
    zoibpatch_layout layout{.type = type};
    for (unsigned i = 0; i < s->count; ++i) {
        auto &o = s->options[i];
        unsigned v = options ? options[i] : o.initial;
        if (o.count ? v >= o.count : v != 0) return ZOIB_EOPTIONS;
        layout.options[i] = v;
    }
    for (auto *p = s->ports; p && p->name; ++p) {
        if (!enabled(*p, layout.options)) continue;
        if (layout.jack_count == std::size(layout.jacks)) return ZOIB_ELIMIT;
        layout.jacks[layout.jack_count++] = descriptor(*p, curve(type->code, p->index, layout.options), layout.options[0]);
    }
    layout.cells = layout.jack_count ? layout.jack_count : 1;
    *out = layout;
    return ZOIB_OK;
}

zoib_result zoibpatch_resolve(const zoib_node *node, const zoib_type *type,
                              const zoib_parameter *param, zoibpatch_jack *out)
{
    if (!param || !out || param->address.cable) return ZOIB_EINVAL;
    auto port = param->address.first;
    if (node && (node->page != port.page || node->key != port.key)) return ZOIB_EINVAL;
    *out = descriptor({nullptr, port.jack, 1, 0, 0}, Curve::Raw, 0);
    auto *s = zoibpatch_match(type);
    if (!node || !s || node->code != s->code) return ZOIB_OK;
    for (unsigned i = 0; i < s->count; ++i)
        if (node->options[i] >= s->options[i].count) return ZOIB_OK;
    for (auto *p = reference.specs[s->code]->ports; p && p->name; ++p) {
        if (p->index == port.jack && p->input && !p->audio && enabled(*p, node->options) &&
            !strcmp(p->name, param->jack.text)) {
            *out = descriptor(*p, curve(node->code, p->index, node->options), node->options[0]);
            break;
        }
    }
    return ZOIB_OK;
}

zoib_result zoibpatch_encode(const zoibpatch_jack *j, zoibpatch_unit unit, double value, uint16_t *raw)
{
    if (!j || !raw || !isfinite(value)) return ZOIB_EINVAL;
    if (!j->scale) return ZOIB_ENOTSUP;
    for (auto &u : std::span(j->units, j->unit_count)) {
        if (unit != u.unit) continue;
        if (unit == ZOIBPATCH_CHOICE) {
            if (value < 0 || value >= j->choice_count || trunc(value) != value) return ZOIB_EINVAL;
            *raw = (uint16_t)round(value * 65535 / (j->choice_count - 1));
        } else {
            double x = inverse(j->scale->curve, j->scale->range, value, unit);
            if (!(x >= 0 && x <= 1)) return ZOIB_EINVAL;
            *raw = (uint16_t)fmin(65535, round(65536 * x));
        }
        return ZOIB_OK;
    }
    return ZOIB_ENOTSUP;
}
