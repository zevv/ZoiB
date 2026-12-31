#pragma once
#include "zmod.h"
#include "ztime_grid.h"

namespace syncgate_meta {
enum class Option { Transport, Quantize, DurationNote, DurationCount };
enum class Jack { Request, Gate, Start, End };

static constexpr zmod_opt options[] = {
    [(int)Option::Transport] = ZTIME_TRANSPORT_OPTION,
    [(int)Option::Quantize] = { .name = "quantize", .help = "",
        ZMOD_VALUES((int)Note::Quarter, ZTIME_NOTES, "immediate") },
    [(int)Option::DurationNote] = { .name = "duration note", .help = "",
        ZMOD_VALUES((int)Note::Quarter, ZTIME_NOTES) },
    [(int)Option::DurationCount] = { .name = "duration count", .help = "",
        ZMOD_VALUES(0, "unlimited", "1", "2", "3", "4", "6", "8", "12", "16", "32") },
};

static constexpr zmod_jackdef jacks[] = {
    [(int)Jack::Request] = ZMOD_CV_IN(.name = "request", .help = ""),
    [(int)Jack::Gate] = ZMOD_CV_OUT(.name = "gate", .help = ""),
    [(int)Jack::Start] = ZMOD_CV_OUT(.name = "start", .help = ""),
    [(int)Jack::End] = ZMOD_CV_OUT(.name = "end", .help = ""),
};

static constexpr zmod_spec metadata = {
    .fid = Fid::SyncGate,
    .quality = Quality::Ugly,
    .name = "Sync Gate",
    .category = ModuleCategory::Cv,
    .help = "",
    .options = options,
    .jacks = jacks,
};
}
