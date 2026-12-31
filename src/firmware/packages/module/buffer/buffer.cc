#include "zhistory.h"
#include "zmod_io.h"

namespace {
enum class Option { Buffer, Capacity };
enum class Jack { In };
constexpr unsigned capacities[] = {4800, 48000, 96000, 192000, 384000, 768000};

struct Buffer {
    zhistory_writer writer;
    ztime_cursor cursor;
    unsigned capacity, next, valid;
    int32_t audio[];
};

static void init(zinst_t *inst, const uint8_t *opts)
{
    unsigned capacity = capacities[opts[(int)Option::Capacity]];
    auto *s = (Buffer *)zmod_alloc_state(inst, ZALLOC_SDRAM,
        sizeof(Buffer) + (capacity + ZOIA_BLOCK) * sizeof(int32_t));
    if (s && zhistory_attach(&s->writer, s->audio, capacity) == ZOIB_OK)
        s->capacity = capacity;
}

static void release(zinst_t *inst)
{
    auto *s = (Buffer *)inst->state;
    if (s && s->capacity) zhistory_detach(&s->writer);
}

static void process(zinst_t *inst)
{
    auto *s = (Buffer *)inst->state;
    ztime_dispatch dispatch;
    if (!s || !s->capacity || zmod_time_enter(&s->cursor, &dispatch) != ZOIB_OK ||
        dispatch != ZTIME_READY) return;

    /* The spare block keeps the previous publication readable in either callback order. */
    const auto *in = zmod_audio_in(inst, (int)Jack::In);
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i) s->audio[s->next + i] = in[i];
    s->next += ZOIA_BLOCK;
    if (s->next == s->capacity + ZOIA_BLOCK) s->next = 0;
    if (s->valid < s->capacity) s->valid += ZOIA_BLOCK;
    zhistory_publish(&s->writer, inst->opt[(int)Option::Buffer], s->next, s->valid);
}

static constexpr zmod_opt options[] = {
    [(int)Option::Buffer] = ZHISTORY_OPTION,
    [(int)Option::Capacity] = { .name = "max time", .help = "",
        ZMOD_VALUES(1, "100 ms", "1 s", "2 s", "4 s", "8 s", "16 s") },
};
static_assert(options[(int)Option::Capacity].nvalues == sizeof capacities / sizeof *capacities);

static constexpr zmod_jackdef jacks[] = {
    [(int)Jack::In] = ZMOD_AUDIO_IN(.name = "audio in", .help = ""),
};

static constexpr zmod_spec buffer = {
    .fid = Fid::Buffer,
    .quality = Quality::Ugly,
    .name = "Buffer",
    .category = ModuleCategory::Audio,
    .help = "",
    .options = options,
    .jacks = jacks,
    .metrics = {},
    .callbacks = { .init = init, .process = process, .free = release },
};
}
ZMOD_REGISTER(buffer);
