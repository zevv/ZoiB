/* A Head never keeps a pointer into Buffer state across callbacks. */
#include "zdiv.h"
#include "zhistory.h"
#include "zmod_io.h"
#include "ztime_grid.h"

namespace {
enum class Option { Buffer, Mode, Count, Transport, Note, Mul, Div };
enum class Mode { Delay, Sync };
enum class Jack { Time, Spread, Out, GainShape };

/* Signed Q20.11 samples: 16 seconds and both interpolation neighbours fit. */
constexpr int ONE = 2048;
constexpr int MIN_DELAY = ZOIA_BLOCK * ONE;
constexpr int MAX_HEADS = 8;
struct Head {
    ztime_cursor cursor;
    unsigned owner;
    Mode mode;
    int count;
    unsigned shape;
    int previous[MAX_HEADS];
};

/* Store only the Q15 blend for each additional tap. Mixing tap i with
 * gain[i] / sum(gain[0..i]) gives a normalized weighted mean without a
 * wide audio accumulator. No exponentiation or division in the mixer. */
struct GainShape {
    char name[16];
    uint16_t blend[MAX_HEADS * (MAX_HEADS - 1) / 2];

    consteval GainShape(const char *label, auto gain) : name{}, blend{}
    {
        for (int i = 0; label[i]; ++i) name[i] = label[i];
        int index = 0;
        for (int n = 2; n <= MAX_HEADS; ++n) {
            double sum = gain(0, n);
            for (int i = 1; i < n; ++i) {
                double g = gain(i, n);
                sum += g;
                blend[index++] = (uint16_t)(32768 * g / sum + 0.5);
            }
        }
    }

    const uint16_t *weights(int n) const { return blend + (n - 1) * (n - 2) / 2; }
};

constexpr double decay(int steps)
{
    double gain = 1;
    while (steps--) gain *= 0.7079457843841379; // -3 dB
    return gain;
}

/* Saved knob order, from the anchor toward the most delayed tap. */
constexpr GainShape shapes[] = {
    {"flat",        [](int, int) { return 1; }},
    {"linear down", [](int i, int n) { return n - i; }},
    {"-3 dB/tap",   [](int i, int) { return decay(i); }},
    {"-6 dB/tap",   [](int i, int) { return decay(2 * i); }},
    {"linear up",   [](int i, int) { return i + 1; }},
    {"+3 dB/tap",   [](int i, int n) { return decay(n - 1 - i); }},
    {"+6 dB/tap",   [](int i, int n) { return decay(2 * (n - 1 - i)); }},
    {"center",      [](int i, int n) { return 1 + (i < n / 2 ? i : n - 1 - i); }},
    {"edges",       [](int i, int n) { return (n + 1) / 2 - (i < n / 2 ? i : n - 1 - i); }},
};
static_assert(sizeof shapes / sizeof *shapes == 9);

/* Nine stops at 0, 1/8, ... 1. The panel passes unsigned Q0.32. */
static unsigned shape_index(uint32_t value)
{
    return ((value >> 28) + 1) >> 1;
}

static void shape_fmt(zjack_t *, int32_t value, char *buf)
{
    ztime_text(buf, shapes[shape_index((uint32_t)value)].name);
}

static int shape_turn(zjack_t *jack, int detents, int)
{
    int index = shape_index((uint32_t)jack->knob << 16);
    index = zf_clamp(index + detents, 0, 8);
    jack->knob = index == 8 ? 65535 : index << 13;
    return 1;
}

static void init(zinst_t *inst, const uint8_t *opts)
{
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(Head));
    if (opts[(int)Option::Count]) {
        auto *shape = zmod_jack_at(inst, (int)Jack::GainShape);
        shape->fmt = shape_fmt;
        shape->turn = shape_turn;
    }
    if ((Mode)opts[(int)Option::Mode] == Mode::Delay)
        zmod_jack_at(inst, (int)Jack::Time)->knob = 16384;
}

/* Make the upper endpoint reachable with the 16-bit knob alone. */
static int scale(zinst_t *inst, Jack jack, int range)
{
    int cv = zmod_control(inst, (int)jack);
    if (cv <= 0) return 0;
    if (cv >= 65535 << 15) return range;
    return zf_mul_rnd(cv, range);
}

/* Same ratio as Sync LFO: mul cycles in div notes. BPM sets duration,
 * independent of transport running, phase and reset. Zero means unavailable. */
static int synced(const uint8_t *opts, unsigned capacity)
{
    ztime_sample sample;
    ztime_status status;
    if (zmod_time_read(opts[(int)Option::Transport], &status, &sample) != ZOIB_OK ||
        status != ZTIME_MATCH || !sample.position.bpm) return 0;
    auto note = (Note)opts[(int)Option::Note];
    unsigned ticks = ztime_note_position(&sample.position, note, 1).width;
    unsigned n = ticks * ZOIA_BLOCK * (1 + opts[(int)Option::Div]);
    unsigned d = sample.position.bpm * (1 + opts[(int)Option::Mul]);
    if (n > capacity * d) return 0;
    unsigned whole = zudiv(n, d);
    return whole * ONE + zudiv((n - whole * d) * ONE + d / 2, d);
}

static int32_t ago(const zhistory_view &v, unsigned age)
{
    if (age > v.valid) return 0;
    unsigned end = v.next < age ? v.next + v.capacity + ZOIA_BLOCK : v.next;
    return v.audio[end - age];
}

/* Slew a changed control over one block. Even the shortest tap's last
 * sample is at least one sample behind next. No per-sample division. */
static void delay(const zhistory_view &v, int from, int to, int32_t *out)
{
    if (from == to && !(to & (ONE - 1))) {
        unsigned age = to / ONE;
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) out[i] = ago(v, age - i);
        return;
    }
    int delta = to - from;
    int step = (delta >> 6) - ONE;
    int remainder = delta & (ZOIA_BLOCK - 1);
    int age = from;
    for (int i = 0; i < ZOIA_BLOCK; ++i) {
        unsigned whole = age / ONE;
        int frac = age & (ONE - 1);
        out[i] = zf_blend_q15(ago(v, whole), ago(v, whole + 1), frac << 4);
        age += step + (i < remainder);
    }
}

/* Slew the blend coefficients over one block without rendering any tap twice. */
static void mix(int32_t *out, const int32_t *tap, int from, int to)
{
    if (from == to) {
        for (int j = 0; j < ZOIA_BLOCK; ++j) out[j] = zf_blend_q15(out[j], tap[j], to);
    } else {
        for (int j = 0; j < ZOIA_BLOCK; ++j) {
            int weight = from + ((to - from) * (j + 1) >> 6);
            out[j] = zf_blend_q15(out[j], tap[j], weight);
        }
    }
}

static bool render(zinst_t *inst, Head &s, const zhistory_view &v, int32_t *out)
{
    auto mode = (Mode)inst->opt[(int)Option::Mode];
    int capacity = v.capacity * ONE;
    int target = mode == Mode::Sync ? synced(inst->opt, v.capacity) : scale(inst, Jack::Time, capacity);
    if (!target && mode == Mode::Sync) return false;
    if (target < MIN_DELAY) target = MIN_DELAY;

    int count = 1 + inst->opt[(int)Option::Count];
    bool reset = s.owner != v.owner || s.mode != mode || s.count != count;
    s.owner = v.owner;
    s.mode = mode;
    s.count = count;
    auto tap = [&](int i, int time, int32_t *dst) {
        delay(v, reset ? time : s.previous[i], time, dst);
        s.previous[i] = time;
    };
    tap(0, target, out);
    if (count == 1) return true;

    int cv = zmod_control(inst, (int)Jack::GainShape);
    unsigned shape = cv > 0 ? shape_index((uint32_t)cv << 1) : 0;
    auto *from = shapes[reset ? shape : s.shape].weights(count);
    auto *to = shapes[shape].weights(count);
    s.shape = shape;
    int spread = scale(inst, Jack::Spread, capacity - target);
    int spacing = zudiv(spread, count - 1);
    int32_t scratch[ZOIA_BLOCK];
    for (int i = 1; i < count; ++i) {
        tap(i, target + (i == count - 1 ? spread : i * spacing), scratch);
        mix(out, scratch, from[i - 1], to[i - 1]);
    }
    return true;
}

static void process(zinst_t *inst)
{
    auto *s = (Head *)inst->state;
    auto *out = zmod_audio_out(inst, (int)Jack::Out);
    ztime_dispatch dispatch;
    if (s && zmod_time_enter(&s->cursor, &dispatch) == ZOIB_OK) {
        if (dispatch == ZTIME_SKIP) return;
        auto *v = zhistory_read(inst->opt[(int)Option::Buffer]);
        if (v && render(inst, *s, *v, out)) return;
    }
    if (s) s->owner = 0;
    for (int i = 0; i < ZOIA_BLOCK; ++i) out[i] = 0;
}

static constexpr zmod_opt options[] = {
    [(int)Option::Buffer] = ZHISTORY_OPTION,
    [(int)Option::Mode] = { .name = "mode", .help = "", ZMOD_VALUES(0, "delay", "sync") },
    [(int)Option::Count] = { .name = "heads", .help = "", ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8") },
    [(int)Option::Transport] = ZTIME_TRANSPORT_OPTION,
    [(int)Option::Note] = { .name = "note", .help = "", ZMOD_VALUES(0, ZTIME_NOTES) },
    [(int)Option::Mul] = { .name = "mul", .help = "", ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8") },
    [(int)Option::Div] = { .name = "div", .help = "", ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8") },
};

static constexpr zmod_jackdef jacks[] = {
    [(int)Jack::Time] = ZMOD_CV_IN(.when = (int)Option::Mode, .mask = 1, .name = "time", .help = ""),
    [(int)Jack::Spread] = ZMOD_CV_IN(.when = (int)Option::Count, .mask = 0xfe, .name = "spread", .help = ""),
    [(int)Jack::Out] = ZMOD_AUDIO_OUT(.name = "audio out", .help = ""),
    [(int)Jack::GainShape] = ZMOD_CV_IN(.when = (int)Option::Count, .mask = 0xfe, .name = "gain shape", .help = ""),
};

static constexpr zmod_spec head = {
    .fid = Fid::Head,
    .quality = Quality::Ugly,
    .name = "Head",
    .category = ModuleCategory::Audio,
    .help = "",
    .options = options,
    .jacks = jacks,
    .metrics = {},
    .callbacks = { .init = init, .process = process },
};
}
ZMOD_REGISTER(head);
