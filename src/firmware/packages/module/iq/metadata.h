#pragma once
#include "zmod.h"

namespace iq_meta {
enum class Jack { Input, OutI, OutQ };

static constexpr zmod_jackdef iq_jacks[] = {
    [(int)Jack::Input] = ZMOD_AUDIO_IN(.name = "in", .help = ""),
    [(int)Jack::OutI] = ZMOD_AUDIO_OUT(.name = "I", .help = ""),
    [(int)Jack::OutQ] = ZMOD_AUDIO_OUT(.name = "Q", .help = ""),
};

static constexpr zmod_spec metadata = {
    .fid = Fid::Iq,
    .quality = Quality::Bad,
    .name = "I/Q",
    .category = ModuleCategory::Audio,
    .help = "Quadrature splitter, one signal on, 90° phase different Q/I signals out.\n",
    .options = {},
    .jacks = iq_jacks,
};
}
