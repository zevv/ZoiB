#pragma once
#include "zoibpatch_group.h"

// Compile-time editor metadata. Neither these tags nor their ordinals go on the wire.
enum class PatchCurve {
    Raw, Tempo, Pitch, Cutoff, Filter, Lfo, LinearLfo, Time, LinearTime,
    Slew, Level, Shift, EqGain, Resonance, FilterQ, OdIn, FuzzIn,
    DriveOut, Tilt, DelayLine, Echo, HallDecay, HallLpf, Interval,
    Choice, Count
};
