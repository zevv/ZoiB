#pragma once
#include "zmod.h"
#include "repitch_steps.h"

namespace repitch_meta {
enum class Jack { AudioIn, Shift, AudioOut };
enum class Option { LowestNote };
constexpr int LOWEST_DEFAULT = 2; /* E1 */

static constexpr zmod_opt repitch_options[] = {
    [(int)Option::LowestNote] = {
        .name = "lowest note",
        .help = "Lowest expected fundamental; lower notes use longer delay and search.",
        ZMOD_VALUES(LOWEST_DEFAULT, "A0", "B0", "E1", "A1", "B1", "E2", "A2"),
    },
};

static constexpr zmod_jackdef repitch_jacks[] = {
    [(int)Jack::AudioIn] = ZMOD_AUDIO_IN(
        .name = "audio in",
        .help = "Mono input.",
    ),

    [(int)Jack::Shift] = ZMOD_CV_IN(
        .name = "shift",
        .help = "Center is unity; 0.1 CV/octave, +/- 5 octaves.",
    ),

    [(int)Jack::AudioOut] = ZMOD_AUDIO_OUT(
        .name = "audio out",
        .help = "Pitch shifted mono output.",
    ),
};

static constexpr zmod_knob knobs[] = {
    { (unsigned)Jack::Shift, REPITCH_KNOB_CENTER, PatchCurve::Shift },
};

static constexpr zmod_spec metadata = {
    .fid = Fid::Repitch,
    .quality = Quality::Good,
    .name = "Repitch",
    .category = ModuleCategory::Effect,
    .help = "Waveform Similarity Overlap-Add pitch shifter",
    .options = repitch_options,
    .jacks = repitch_jacks,
    .group = ZOIBPATCH_PITCH,
    .knobs = knobs,
};
}
