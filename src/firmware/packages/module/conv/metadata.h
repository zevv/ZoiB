#pragma once
#include "zmod.h"

namespace conv_meta {
enum class Jack { Send, Left, Right };

static constexpr zmod_opt conv_options[] = {
    {
        .name = "file",
        .help = "Select /ZOIB/*.ZIR. Make it with zoib ir compile.",
        ZMOD_VALUES(0, "browse"),
    }
};

static constexpr zmod_jackdef conv_jacks[] = {
    [(int)Jack::Send] = ZMOD_AUDIO_IN(.name = "send", .help = "Mono send. Leave headroom."),
    [(int)Jack::Left] = ZMOD_AUDIO_OUT(.name = "wet L", .help = "Left wet return."),
    [(int)Jack::Right] = ZMOD_AUDIO_OUT(.name = "wet R", .help = "Right wet return.")
};

static constexpr zmod_spec metadata = {
    .fid = Fid::Conv,
    .quality = Quality::Ugly,
    .name = "IR Room",
    .category = ModuleCategory::Effect,
    .help = "Mono to stereo wet. Select an IR in /ZOIB",
    .options = conv_options,
    .jacks = conv_jacks,
    .group = ZOIBPATCH_REVERB,
};
}
