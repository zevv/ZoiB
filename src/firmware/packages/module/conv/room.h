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
    unsigned peak, clear;
    struct engine *dsp;
    struct scratch *fast;
    room_prepare prepare;
};

zoib_result room_attach(zinst_t *inst, room_prepare prepare);
int room_browsing(void);

/* Stock Edit Module callbacks. */
typedef void (*room_edit_done)(const uint8_t *opts);
int room_special(zinst_t *inst, int index);
void room_pick(zinst_t *inst, int index, room_edit_done done);
const char *room_label(int instance, int index, int value);

#endif
