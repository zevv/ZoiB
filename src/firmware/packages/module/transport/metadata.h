#pragma once
#include "zmod.h"
#include "ztime.h"
#include "ztempo.h"

namespace transport_meta {
enum class Jack { Tempo, Run, Reset };
enum class Option { MeterBeats, MeterNote, TransportId, Clock };
enum class ClockSource : uint8_t { RateCv, Tap, MidiSlave, MidiMaster };

static constexpr zmod_opt transport_options[] = {
    [(int)Option::MeterBeats] = {
        .name = "meter beats",
        .help = "Top of meter. Latest requested meter takes effect on the next old downbeat, or reset.",
        ZMOD_VALUES(3, "1", "2", "3", "4", "5", "6", "7", "8"),
    },

    [(int)Option::MeterNote] = {
        .name = "meter note",
        .help = "Bottom of meter. A stopped Transport keeps its old meter until reset or the next downbeat.",
        ZMOD_VALUES(1, "2", "4", "8", "16"),
    },

    [(int)Option::TransportId] = ZTIME_TRANSPORT_OPTION,
    [(int)Option::Clock] = {
        .name = "clock",
        .help = "CV sets rate. Tap aligns each quarter pulse; three taps set tempo. MIDI in follows transport. MIDI out sends clock while running.",
        ZMOD_VALUES((int)ClockSource::RateCv, "CV", "tap", "midi in", "midi out"),
    },
};

static constexpr zmod_jackdef transport_jacks[] = {
    [(int)Jack::Tempo] = ZMOD_CV_IN(
        .name = "tempo",
        .help = "Stock exponential rate CV. 20 to 300 BPM, default 66. Click for BPM, Hz or ms. Turn left again at minimum for zero bias.",
    ),

    [(int)Jack::Run] = ZMOD_CV_IN(
        .name = "run",
        .help = "Press to toggle. Right runs, left stops. Defaults running. Set stopped for an external gate. Threshold 0.5.",
    ),

    [(int)Jack::Reset] = ZMOD_CV_IN(
        .name = "reset",
        .help = "Press the encoder or send a rising gate at 0.5 to return to zero and apply the requested meter.",
    ),
};

static constexpr zmod_knob knobs[] = {
    { (unsigned)Jack::Tempo, ztempo_knob[ZTEMPO_DEFAULT - ZTEMPO_MIN], PatchCurve::Tempo },
    { (unsigned)Jack::Run, 65535 },
};

static constexpr zmod_spec metadata = {
    .fid = Fid::Transport,
    .quality = Quality::Good,
    .name = "Transport",
    .category = ModuleCategory::Cv,
    .help = "Time transport master",
    .options = transport_options,
    .jacks = transport_jacks,
    .group = ZOIBPATCH_CLOCK,
    .knobs = knobs,
};
}
