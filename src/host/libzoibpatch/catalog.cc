/* Host interpretation of module types, independent of the command language. */
#include "zoibpatch.h"
#include "zpatchmeta.h"
#include "zpatchoptions.h"
#include <math.h>
#include <span>
#include <string.h>

using Curve = PatchCurve;

struct zoibpatch_scale {
    Curve curve;
    unsigned samples;
    constexpr zoibpatch_scale(Curve c = Curve::Raw, unsigned n = 0) : curve(c), samples(n) {}
};

namespace {
struct port_spec {
    const char *name;
    uint8_t index, input, audio;
    uint16_t knob;
    uint64_t when[ZOIB_OPTIONS]; // zero: independent, otherwise allowed values
    zoibpatch_scale scale;
    std::span<const char *const> choices;
};
struct module_spec {
    const char *name;
    unsigned count;
    zoibpatch_group group;
    zoibpatch_option options[ZOIB_OPTIONS];
    const port_spec *ports;
    const char *help;
};

#include "stock.inc"
const struct { uint16_t code; module_spec spec; } custom[] = {
#include "custom.inc"
    {0}
};

// Stock IDs have holes, custom IDs don't follow build order.
struct catalogue {
    zoibpatch_type types[std::size(stock) + std::size(custom)]{};
    const module_spec *specs[2 * ZOIB_CUSTOM_TYPE]{};
    size_t count = 0;
    catalogue() {
        for (size_t i = 0; i < std::size(stock); ++i) if (stock[i].name) specs[i] = &stock[i];
        for (auto &t : custom) if (t.code) specs[t.code] = &t.spec;
        for (uint16_t i = 0; i < std::size(specs); ++i) {
            if (auto *s = specs[i]) types[count++] = {i, s->name, s->help, s->count, s->options, s->group};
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

std::span<const zoibpatch_unit_spec> describe(Curve c)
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
    case Choice: return units<ZOIBPATCH_CHOICE>;
    default: return units<>;
    }
}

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
double inverse(zoibpatch_scale scale, double v, zoibpatch_unit unit)
{
    using enum Curve;
    Curve c = scale.curve;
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
        // The read head is quantized down to whole samples, with 65 reserved.
        if (v == 0) return 0;
        v *= 48000;
        if (v >= 1 && v + 65 <= scale.samples) return log(round(v) + 0.5) / log(scale.samples);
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

zoibpatch_jack descriptor(const port_spec &p)
{
    zoibpatch_jack j{p.name, p.index, p.input, p.audio, p.knob};
    if (j.input && !j.audio) {
        j.scale = &p.scale;
        j.choices = p.choices.data();
        j.choice_count = p.choices.size();
        auto list = describe(p.scale.curve);
        j.units = list.data();
        j.unit_count = list.size();
    }
    return j;
}
} // namespace

unsigned zoibpatch_abi_version(void) { return ZOIBPATCH_ABI_VERSION; }

const zoibpatch_type *zoibpatch_reference(unsigned code)
{
    for (auto &s : std::span(reference.types, reference.count)) if (s.code == code) return &s;
    return nullptr;
}

const zoibpatch_type *zoibpatch_catalogue(size_t *count)
{
    if (!count) return nullptr;
    *count = reference.count;
    return reference.types;
}

const zoibpatch_type *zoibpatch_match(const zoib_type *type)
{
    auto *s = type ? zoibpatch_reference(type->code) : nullptr;
    if (!s || strcmp(s->name, type->name.text) || s->count != type->count) return nullptr;
    for (unsigned i = 0; i < s->count; ++i) {
        auto &o = type->options[i];
        auto &a = s->options[i];
        if (strcmp(o.name.text, a.name) || o.count != a.count) return nullptr;
        if (!o.named) {
            if (s->code >= ZOIB_CUSTOM_TYPE) return nullptr;
            continue;
        }
        if (o.count > std::size(o.choices)) return nullptr;
        for (unsigned j = 0; j < o.count; ++j)
            if (strcmp(o.choices[j].text, a.labels[j])) return nullptr;
    }
    return s;
}

zoib_result zoibpatch_preview(const zoibpatch_type *type, const uint8_t *options, zoibpatch_layout *out)
{
    if (!type || !out || zoibpatch_reference(type->code) != type) return ZOIB_EINVAL;
    auto *s = reference.specs[type->code];
    zoibpatch_layout layout{.type = type};
    for (unsigned i = 0; i < s->count; ++i) {
        auto &o = s->options[i];
        unsigned v = options ? options[i] : o.initial;
        if (o.count ? v >= o.count : v != 0) return ZOIB_EOPTIONS;
        layout.options[i] = v;
    }
    if (!patch_options_fit(type->code, layout.options)) return ZOIB_EOPTIONS;
    for (auto *p = s->ports; p && p->name; ++p) {
        if (!enabled(*p, layout.options)) continue;
        if (layout.jack_count == std::size(layout.jacks)) return ZOIB_ELIMIT;
        layout.jacks[layout.jack_count++] = descriptor(*p);
    }
    layout.cells = layout.jack_count ? layout.jack_count : 1;
    *out = layout;
    return ZOIB_OK;
}

zoib_result zoibpatch_preview_edit(const zoibpatch_type *type, const zoib_node *node,
                                   const zoib_edit *edit, zoibpatch_layout *out)
{
    if (!type || !edit || !out || zoibpatch_reference(type->code) != type ||
        (node && node->code != type->code)) return ZOIB_EINVAL;
    if (edit->mask >> type->count) return ZOIB_EOPTIONS;
    uint8_t opts[ZOIB_OPTIONS]{};
    for (unsigned i = 0; i < type->count; ++i)
        opts[i] = edit->mask & (1u << i) ? edit->options[i] : node ? node->options[i] : type->options[i].initial;
    return zoibpatch_preview(type, opts, out);
}

static const zoibpatch_type *live_layout(const zoibpatch_module *m, const zoib_type *type, zoibpatch_layout &layout)
{
    auto *s = zoibpatch_match(type);
    if (!m || !s || m->node.code != s->code || (m->jack_count && !m->jacks) ||
        zoibpatch_preview(s, m->node.options, &layout) || m->jack_count != layout.jack_count) return nullptr;
    for (unsigned i = 0; i < layout.jack_count; ++i) {
        auto &j = m->jacks[i];
        auto &p = layout.jacks[i];
        if (j.port.page != m->node.page || j.port.key != m->node.key || j.port.jack != p.index ||
            j.input != p.input || j.audio != p.audio || strcmp(j.name.text, p.name)) return nullptr;
    }
    return s;
}

const zoibpatch_type *zoibpatch_match_module(const zoibpatch_module *m, const zoib_type *type)
{
    zoibpatch_layout layout;
    return live_layout(m, type, layout);
}

zoib_result zoibpatch_resolve(const zoibpatch_module *m, const zoib_type *type,
                              const zoib_parameter *param, zoibpatch_jack *out)
{
    if (!param || !out || param->address.cable) return ZOIB_EINVAL;
    auto port = param->address.first;
    if (m && (m->node.page != port.page || m->node.key != port.key)) return ZOIB_EINVAL;
    static constexpr port_spec unknown{nullptr, 0, 1, 0, 0};
    *out = descriptor(unknown);
    out->index = port.jack;
    zoibpatch_layout layout;
    if (!live_layout(m, type, layout)) return ZOIB_OK;
    // PARAMS labels are limited to 15 bytes; GRAPH above checked the full name.
    for (const auto &p : std::span(layout.jacks, layout.jack_count)) {
        if (p.index == port.jack && p.input && !p.audio && !strncmp(p.name, param->jack.text, 15)) {
            *out = p;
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
            if (j->choice_count < 2 || value < 0 || value >= j->choice_count || trunc(value) != value) return ZOIB_EINVAL;
            *raw = (uint16_t)round(value * 65535 / (j->choice_count - 1));
        } else {
            double x = inverse(*j->scale, value, unit);
            if (!(x >= 0 && x <= 1)) return ZOIB_EINVAL;
            *raw = (uint16_t)fmin(65535, round(65536 * x));
        }
        return ZOIB_OK;
    }
    return ZOIB_ENOTSUP;
}
