#pragma once
#include "zmod.h"

namespace nam_meta {
enum class Jack { Input, Output };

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

static constexpr zmod_spec metadata = {
    .fid = Fid::Nam,
    .quality = Quality::Bad,
    .name = "NAM", .category = ModuleCategory::Effect,
    .help = "Mono A2 Lite. Select a model in /ZOIB.",
    .options = nam_options,
    .jacks = nam_jacks,
    .group = ZOIBPATCH_NONLINEAR,
};
}
