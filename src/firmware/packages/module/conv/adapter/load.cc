/* ZIR1 check and partition preparation share the foreground reader's
 * lifetime, not the editor's temporary instance or the audio interrupt.
 * The engine reads the taps in place: the file is borrowed until release. */
#include "room.h"

constexpr int CRC_STEP = 8192;
static struct {
    const struct zir_file *file;
    unsigned bytes, checked;
    uint32_t crc;
    struct room_ir ir;
} load;

static void reset(zinst_t *inst)
{
    struct room *room = (struct room *)inst->state;
    room->peak = room->clear = 0;
}

static int accept(unsigned bytes) { return zir_size(bytes); }

static zoib_result begin(zinst_t *inst, const void *data, unsigned bytes)
{
    (void)inst;
    const struct zir_file *file = (const zir_file *)data;
    if ((uintptr_t)data & 3) return ZOIB_EINVAL;
    zoib_result r = zir_header(file, bytes);
    if (r != ZOIB_OK) return r;
    load.file = file;
    load.bytes = bytes;
    load.checked = 8;
    load.crc = ~0u;
    return ZOIB_OK;
}

static zoib_result step(zinst_t *inst, int *done)
{
    struct room *room = (struct room *)inst->state;
    if (load.checked < load.bytes) {
        /* Bounded CRC work per dispatch, all before the first partition. */
        unsigned n = load.bytes - load.checked;
        if (n > CRC_STEP) n = CRC_STEP;
        load.crc = zir_crc(load.crc, (const uint8_t *)load.file + load.checked, n);
        load.checked += n;
        *done = 0;
        if (load.checked < load.bytes) return ZOIB_OK;
        if (~load.crc != load.file->crc) return ZOIB_EINTEGRITY;
        load.ir = (struct room_ir){load.file->taps, load.file->frames, load.file->shift};
        return ZOIB_OK;
    }
    return room->prepare(room, &load.ir, done);
}

static void release(void) { memset(&load, 0, sizeof load); }

const struct asset_format asset_format = {
    .type = { .title = "IR", .suffix = ".ZIR", .def = "ROOM.ZIR", .plural = "IRs", .busy = asset_busy },
    .accept = accept,
    .reset = reset, .begin = begin, .step = step, .release = release
};

zoib_result room_attach(zinst_t *inst, room_prepare build)
{
    struct room *room = (struct room *)inst->state;
    zoib_result r = asset_attach(inst, room ? &room->status : 0);
    if (r == ZOIB_OK) room->prepare = build;
    return r;
}
