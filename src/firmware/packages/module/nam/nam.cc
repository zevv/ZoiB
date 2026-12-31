#include "zoia.h"
#include "zmod_io.h"
#include "nam.h"
#include "bfin.hh"

using bfin::cycles;
#define NAM_PEDAL 1
#include "znam_engine.h"
ZOIB_ASSERT(BLOCK == ZOIA_BLOCK, nam_block_size);

namespace {
enum class Jack { Input, Output };
}

static void init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    struct nam_state *s = (nam_state *)zmod_alloc_state(inst, ZALLOC_SDRAM, NAM_STORAGE);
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
    struct nam_state *s = (nam_state *)inst->state;
    asset_detach(inst);
    if (s) nam_fast_free(s->fast);
}

static void process(zinst_t *inst)
{
    struct nam_state *s = (nam_state *)inst->state;
    int32_t *out = zmod_audio_out(inst, (int)Jack::Output);
    int status = s ? s->status : -ZOIB_ENOMEM;
    if (status == (int)AssetStatus::Ready) {
        /* A partial render invalidates history. Only a fresh load can resume. */
        if (render(&s->model, s->fast, &s->history, zmod_audio_in(inst, (int)Jack::Input), out, cycles()))
            status = -ZOIB_ELIMIT;
        s->status = status;
    }
    if (status != (int)AssetStatus::Ready)
        for (int n = 0; n < BLOCK; ++n) out[n] = 0;
}

/* READING, READY or -zoib_result. */
static uint32_t state(zinst_t *inst)
{
    const struct nam_state *s = (const nam_state *)inst->state;
    return (uint32_t)(s ? s->status : -ZOIB_ENOMEM);
}
ZMOD_METRIC_TABLE(nam_metrics, ZMOD_METRIC_FN(state, state));

static constexpr zmod_opt nam_options[] = {
    {
        .name = "file", .help = "Choose /ZOIB/*.ZNA. Default MODEL.ZNA.",
        ZMOD_VALUES(0, "browse"),
    }
};

static constexpr zmod_jackdef nam_jacks[] = {
    [(int)Jack::Input] = ZMOD_AUDIO_IN(.name = "in", .help = "Mono input."),
    [(int)Jack::Output] = ZMOD_AUDIO_OUT(.name = "out", .help = "Mono capture output.")
};

static constexpr zmod_spec nam = {
    .fid = Fid::Nam,
    .quality = Quality::Bad,
    .name = "NAM", .category = ModuleCategory::Effect,
    .help = "Mono A2 Lite. Select a model in /ZOIB.",
    .options = nam_options,
    .jacks = nam_jacks,
    .metrics = nam_metrics,
    .callbacks = { .init = init, .process = process, .free = drop }
};
ZASSET_REGISTER(nam);
