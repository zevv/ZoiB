/* WAV conversion and partition preparation share the foreground reader's
 * lifetime, not the editor's temporary instance or the audio interrupt. */
#include "room.h"
#include "file.h"
#include "wav.h"

static struct room_wav wav;

static void reset(zinst_t *inst)
{
    struct room *room = inst->state;
    room->peak = room->clear = 0;
}

static zoib_result begin(zinst_t *inst, const void *data, unsigned bytes)
{
    (void)inst;
    return wav_decode(data, bytes, &wav);
}

static zoib_result step(zinst_t *inst, int *done)
{
    struct room *room = inst->state;
    if (!wav.ir.samples) {
        *done = 0;
        if (wav_step(&wav)) asset_drop_file(); /* converted PCM is independent */
        return ZOIB_OK;
    }
    return room->prepare(room, &wav.ir, done);
}

static void release(void) { wav_release(&wav); }

const struct asset_format asset_format = {
    .browsing = room_browsing, .filename = room_filename, .accept = wav_size,
    .reset = reset, .begin = begin, .step = step, .release = release
};

zoib_result room_attach(zinst_t *inst, room_prepare build)
{
    struct room *room = inst->state;
    zoib_result r = asset_attach(inst, room ? &room->status : 0);
    if (r == ZOIB_OK) room->prepare = build;
    return r;
}
