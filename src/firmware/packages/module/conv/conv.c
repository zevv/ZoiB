/* IR Room: wet-only convolution. One mono send, two returns, no dry path. */
#include "room.h"
#include "engine.h"

enum { SEND, LEFT, RIGHT, STATUS, PEAK };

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
    struct room *room = zmod_alloc_state(inst, ZALLOC_SDRAM, sizeof *room);
    if (!room) return;
    /* The stock editor builds a temporary instance on selection. Its
     * options are copied into the original; it must not start another read. */
    zoib_result result = room_attach(inst, build_ir);
    if (result != ZOIB_OK) {
        room->status = -(int)result;
        return;
    }
    room->fast = fw_alloc(ZALLOC_FAST, sizeof *room->fast);
    /* The stock allocator falls back to SDRAM. A slow tile misses deadlines. */
    uintptr_t base = (uintptr_t)room->fast;
    if (base >= 0xff800000u && base <= 0xff804000u - sizeof *room->fast)
        room->dsp = fw_alloc(ZALLOC_SDRAM, sizeof *room->dsp);
    if (!room->dsp) {
        if (room->fast) fw_free(room->fast);
        room->fast = 0;
        asset_detach(inst);
        room->status = -ZOIB_ENOMEM;
    }
}

static void room_free(zinst_t *inst)
{
    struct room *room = inst->state;
    if (!room) return;
    asset_detach(inst);
    if (room->fast) fw_free(room->fast);
    if (room->dsp) fw_free(room->dsp);
}

static unsigned cycles(void)
{
    unsigned n;
    __asm__ volatile("%0 = CYCLES;" : "=d"(n) : : "memory");
    return n;
}

static void room_process(zinst_t *inst)
{
    struct room *room = inst->state;
    int32_t *left = zmod_audio_out(inst, LEFT), *right = zmod_audio_out(inst, RIGHT);
    int status = room ? room->status : -ZOIB_ENOMEM;
    if (status == READY) {
        unsigned start = cycles();
        render(room->dsp, zmod_audio_in(inst, SEND), left, right);
        unsigned elapsed = cycles() - start;
        if (elapsed > room->peak) room->peak = elapsed;
    } else {
        for (int k = 0; k < ZOIA_BLOCK; ++k) left[k] = right[k] = 0;
    }
    zmod_cv_out(inst, STATUS, status == READY ? 0x7fffffff :
                status == PREPARING ? 0x40000000 : status*0x04000000);
    unsigned peak = room ? room->peak : 0;
    zmod_cv_out(inst, PEAK, peak >= 524288 ? 0x7fffffff : (int32_t)(peak << 12));
}

static const struct zmod_spec conv = {
    .fid = 9,
    .quality = ZOIB_UGLY,
    .name = "IR Room",
    .category = ZMOD_EFFECT,
    .help = "Mono to stereo wet. Select an IR in /ZOIB",
    .options = ZMOD_OPTIONS({
        .name = "file",
        .help = "Select /ZOIB/*.WAV. Mono/stereo integer PCM, max 4 sec. Short names only.",
        .values = ZMOD_VALUES("browse"),
    }),
    .jacks = ZMOD_JACKS(
        [SEND] = ZMOD_AUDIO_IN(.name = "send", .help = "Mono send. Leave headroom."),
        [LEFT] = ZMOD_AUDIO_OUT(.name = "wet L", .help = "Left wet return."),
        [RIGHT] = ZMOD_AUDIO_OUT(.name = "wet R", .help = "Right wet return."),
        [STATUS] = ZMOD_CV_OUT(.name = "status", .help = "0 read, .5 prepare, 1 ready, negative error / 32."),
        [PEAK] = ZMOD_CV_OUT(.name = "peak", .help = "Max render cycles / 524288 for this IR.")
    ),
    .callbacks = { .init = room_init, .process = room_process, .free = room_free },
};

ZMOD_REGISTER_EDITOR(conv, room_label, room_special, room_pick);
