/* IR Room: wet-only convolution. One mono send, two returns, no dry path. */
#include "room.h"
#include "engine.h"
#include "bfin.hh"

#include "metadata.h"
using namespace conv_meta;

static zoib_result build_ir(struct room *room, const struct room_ir *ir, int *done)
{
    /* The audio IRQ is muted until publication. Discard history in bounded
     * chunks on reload, including after an interrupted preparation. */
    if (room->clear < sizeof *room->dsp) {
        unsigned n = sizeof *room->dsp - room->clear;
        if (n > 32768) n = 32768;
        memset((uint8_t *)room->dsp + room->clear, 0, n);
        room->clear += n;
        *done = 0;
    } else {
        room->dsp->fast = room->fast;
        *done = prepare(room->dsp, ir);
    }
    return ZOIB_OK;
}

static void room_init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    struct room *room = (struct room *)zmod_alloc_state(inst, ZALLOC_SDRAM, sizeof *room);
    if (!room) return;
    /* The stock editor builds a temporary instance on selection. Its
     * options are copied into the original; it must not start another read. */
    zoib_result result = room_attach(inst, build_ir);
    if (result != ZOIB_OK) {
        room->status = -(int)result;
        return;
    }
    /* The stock allocator falls back to SDRAM: slower, but correct. */
    room->fast = (scratch *)fw_alloc(ZALLOC_FAST, sizeof *room->fast);
    if (room->fast)
        room->dsp = (engine *)fw_alloc(ZALLOC_SDRAM, sizeof *room->dsp);
    if (!room->dsp) {
        if (room->fast) fw_free(room->fast);
        room->fast = 0;
        asset_detach(inst);
        room->status = -ZOIB_ENOMEM;
    }
}

static void room_free(zinst_t *inst)
{
    struct room *room = (struct room *)inst->state;
    if (!room) return;
    asset_detach(inst);
    if (room->fast) fw_free(room->fast);
    if (room->dsp) fw_free(room->dsp);
}

static void room_process(zinst_t *inst)
{
    struct room *room = (struct room *)inst->state;
    int32_t *left = zmod_audio_out(inst, (int)Jack::Left), *right = zmod_audio_out(inst, (int)Jack::Right);
    int status = room ? room->status : -ZOIB_ENOMEM;
    if (status == (int)AssetStatus::Ready) {
        unsigned start = bfin::cycles();
        render(room->dsp, zmod_audio_in(inst, (int)Jack::Send), left, right);
        unsigned elapsed = bfin::cycles() - start;
        if (elapsed > room->peak) room->peak = elapsed;
    } else {
        for (int k = 0; k < ZOIA_BLOCK; ++k) left[k] = right[k] = 0;
    }
}

/* READING, PREPARING, READY or -zoib_result. */
static uint32_t state(zinst_t *inst)
{
    const struct room *room = (const struct room *)inst->state;
    return (uint32_t)(room ? room->status : -ZOIB_ENOMEM);
}
ZMOD_METRIC_TABLE(room_metrics, ZMOD_METRIC_FN(state, state), ZMOD_METRIC_VAR(peak, struct room, peak));

static constexpr auto conv = metadata.bind({ .init = room_init, .process = room_process, .free = room_free },
                                            room_metrics);

ZASSET_REGISTER(conv);
