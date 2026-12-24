#ifndef CONV_IR_H
#define CONV_IR_H

#include "zint.h"

/* Stereo interleaved taps. Value = Q31 mantissa * 2^shift. Converted
 * filters may need headroom; native PCM is always shift 0. */
enum { ROOM_RATE = 48000, ROOM_FRAMES = 4 * ROOM_RATE };
struct room_ir {
    const int32_t *samples;
    int frames, shift;
};

#endif
