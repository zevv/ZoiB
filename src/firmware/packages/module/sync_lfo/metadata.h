#pragma once
#include "zmod.h"
#include "ztime_grid.h"

namespace sync_lfo_meta {
enum class Jack { Output };
enum class Option { Note, Mul, Div, Wave, Id };
enum class Wave : uint8_t { Saw, Triangle, Square, Trigger, Sine };

static constexpr zmod_opt sync_lfo_options[] = {
    [(int)Option::Note] = {
        .name = "note",
        .help = "Bar follows meter; all note lengths follow quarter time.",
        ZMOD_VALUES((int)Note::Quarter, ZTIME_NOTES),
    },

    [(int)Option::Mul] = {
        .name = "mul",
        .help = "Cycles per span of div selected notes.",
        ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [(int)Option::Div] = {
        .name = "div",
        .help = "Span in the selected note or bar units.",
        ZMOD_VALUES(0, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [(int)Option::Wave] = {
        .name = "wave",
        .help = "Unipolar saw, triangle, square (50% duty), one-block trigger, or sine.",
        ZMOD_VALUES((int)Wave::Saw, "saw", "triangle", "square", "trigger", "sine"),
    },

    [(int)Option::Id] = ZTIME_TRANSPORT_OPTION,
};

static constexpr zmod_jackdef sync_lfo_jacks[] = {
    [(int)Jack::Output] = ZMOD_CV_OUT(
        .name = "out",
        .help = "Unipolar CV. Continuous waves hold phase while stopped; trigger stays low. Zero without valid time.",
    ),
};

static constexpr zmod_spec metadata = {
    .fid = Fid::SyncLfo,
    .quality = Quality::Good,
    .name = "Sync LFO",
    .category = ModuleCategory::Cv,
    .help = "Transport-synced modulation and trigger pulses.",
    .options = sync_lfo_options,
    .jacks = sync_lfo_jacks,
    .group = ZOIBPATCH_MODULATION,
};
}
