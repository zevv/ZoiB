#ifndef CONV_IR_H
#define CONV_IR_H

#include "zir.h"

/* Stereo interleaved taps. Value = Q31 mantissa * 2^shift. */
constexpr int ROOM_RATE = ZIR_RATE, ROOM_FRAMES = ZIR_FRAMES;
struct room_ir {
    const int32_t *samples;
    int frames, shift;
};

#endif
