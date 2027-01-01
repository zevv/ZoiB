#pragma once
#include "zmod.h"
#include "zhistory.h"

namespace buffer_meta {
enum class Option { Buffer, Capacity };
enum class Jack { In };

static constexpr zmod_opt options[] = {
    [(int)Option::Buffer] = ZHISTORY_OPTION,
    [(int)Option::Capacity] = { .name = "max time", .help = "",
        ZMOD_VALUES(1, "100 ms", "1 s", "2 s", "4 s", "8 s", "16 s") },
};

static constexpr zmod_jackdef jacks[] = {
    [(int)Jack::In] = ZMOD_AUDIO_IN(.name = "audio in", .help = ""),
};

static constexpr zmod_spec metadata = {
    .fid = Fid::Buffer,
    .quality = Quality::Ugly,
    .name = "Buffer",
    .category = ModuleCategory::Audio,
    .help = "",
    .options = options,
    .jacks = jacks,
    .group = ZOIBPATCH_DELAY,
};
}
