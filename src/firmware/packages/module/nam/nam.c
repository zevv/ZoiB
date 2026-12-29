#include "zoia.h"
#include "zmod_io.h"
#include "nam.h"

static inline unsigned cycles(void)
{
    unsigned n;
    __asm__ volatile("%0 = CYCLES;" : "=d"(n) : : "memory");
    return n;
}
#define NAM_PEDAL 1
#include "znam_engine.h"
ZOIB_ASSERT(BLOCK == ZOIA_BLOCK, nam_block_size);

enum { INPUT, OUTPUT };

static void init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    struct nam_state *s = zmod_alloc_state(inst, ZALLOC_SDRAM, NAM_STORAGE);
    if (!s) return;
    zoib_result result = asset_attach(inst, &s->status);
    if (result != ZOIB_OK) {
        s->status = -(int)result;
        return;
    }
    s->fast = nam_fast_alloc(&s->history);
    if (!s->fast) {
        asset_detach(inst);
        s->status = -ZOIB_ENOMEM;
    }
}

static void drop(zinst_t *inst)
{
    struct nam_state *s = inst->state;
    asset_detach(inst);
    if (s) nam_fast_free(s->fast);
}

static void process(zinst_t *inst)
{
    struct nam_state *s = inst->state;
    int32_t *out = zmod_audio_out(inst, OUTPUT);
    int status = s ? s->status : -ZOIB_ENOMEM;
    if (status == READY) {
        /* A partial render invalidates history. Only a fresh load can resume. */
        if (render(&s->model, s->fast, &s->history, zmod_audio_in(inst, INPUT), out, cycles()))
            status = s->status = -ZOIB_ELIMIT;
    }
    if (status != READY)
        for (int n = 0; n < BLOCK; ++n) out[n] = 0;
}

/* READING, READY or -zoib_result. */
static uint32_t state(zinst_t *inst)
{
    const struct nam_state *s = inst->state;
    return (uint32_t)(s ? s->status : -ZOIB_ENOMEM);
}
ZMOD_METRIC_TABLE(nam_metrics, ZMOD_METRIC_FN(state, state));

static const struct zmod_spec nam = {
    .fid = 14,
    .quality = ZOIB_BAD,
    .name = "NAM", .category = ZMOD_EFFECT,
    .help = "Mono A2 Lite. Select a model in /ZOIB.",
    .options = ZMOD_OPTIONS({
        .name = "file", .help = "Choose /ZOIB/*.ZNA. Default MODEL.ZNA.",
        .values = ZMOD_VALUES("browse"),
    }),
    .jacks = ZMOD_JACKS(
        [INPUT] = ZMOD_AUDIO_IN(.name = "in", .help = "Mono input."),
        [OUTPUT] = ZMOD_AUDIO_OUT(.name = "out", .help = "Mono capture output.")
    ),
    .metrics = ZMOD_METRICS(nam_metrics),
    .callbacks = { .init = init, .process = process, .free = drop }
};
ZASSET_REGISTER(nam);
