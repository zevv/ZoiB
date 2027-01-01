#pragma once
#include "zmod.h"
#include "zhistory.h"
#include "ztime_grid.h"

namespace head_meta {
enum class Option { Buffer, Mode, Count, Transport, Note, Mul, Div };
enum class Mode { Delay, Sync };
enum class Jack { Time, Spread, Out, GainShape };

static constexpr zmod_opt options[] = {
    [(int)Option::Buffer] = ZHISTORY_OPTION,
    [(int)Option::Mode] = { .name = "mode", .help = "", ZMOD_VALUES(0, "delay", "sync") },
    [(int)Option::Count] = { .name = "heads", .help = "", ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8") },
    [(int)Option::Transport] = ZTIME_TRANSPORT_OPTION,
    [(int)Option::Note] = { .name = "note", .help = "", ZMOD_VALUES(0, ZTIME_NOTES) },
    [(int)Option::Mul] = { .name = "mul", .help = "", ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8") },
    [(int)Option::Div] = { .name = "div", .help = "", ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8") },
};

static constexpr zmod_jackdef jacks[] = {
    [(int)Jack::Time] = ZMOD_CV_IN(.when = (int)Option::Mode, .mask = 1, .name = "time", .help = ""),
    [(int)Jack::Spread] = ZMOD_CV_IN(.when = (int)Option::Count, .mask = 0xfe, .name = "spread", .help = ""),
    [(int)Jack::Out] = ZMOD_AUDIO_OUT(.name = "audio out", .help = ""),
    [(int)Jack::GainShape] = ZMOD_CV_IN(.when = (int)Option::Count, .mask = 0xfe, .name = "gain shape", .help = ""),
};

static constexpr zmod_knob knobs[] = {
    { (unsigned)Jack::Time, 16384 },
};

static constexpr zmod_spec metadata = {
    .fid = Fid::Head,
    .quality = Quality::Ugly,
    .name = "Head",
    .category = ModuleCategory::Audio,
    .help = "",
    .options = options,
    .jacks = jacks,
    .group = ZOIBPATCH_DELAY,
    .knobs = knobs,
};
}
