#ifndef CONV_ROOM_H
#define CONV_ROOM_H

#include "ir.h"
#include "zoia.h"
#include "zasset.h"

/* Instance lifetime. The foreground owns the engine until it publishes
 * READY. While READY only the audio callback writes the engine and peak. */
struct room;
typedef zoib_result (*room_prepare)(struct room *, const struct room_ir *, int *done);
struct room {
    volatile int status; /* or negative zoib_result */
    uint32_t peak, clear; /* peak render cycles per block for this IR */
    struct engine *dsp;
    struct scratch *fast;
    room_prepare prepare;
};

zoib_result room_attach(zinst_t *inst, room_prepare prepare);

#endif
