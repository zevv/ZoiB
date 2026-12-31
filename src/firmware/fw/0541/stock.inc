/* Stock module metadata for the ZOIA 5.41 patch format. */
#if ZOIB_FW_VERSION != 0x0541
#error "Stock catalogue firmware version mismatch"
#endif

// 5.41 0x59dac, 0x59e44, 0x1078258.
constexpr const char *keys[] = { "A", "A#", "B", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#" };
constexpr const char *scales[] = {
    "chromatic", "major", "natural-minor", "harmonic-minor", "melodic-minor",
    "harmonic-major", "dorian", "phrygian", "lydian", "mixolydian", "locrian", "major-locrian",
    "ahava-raba", "akebono", "bhairav", "marwa", "purvi", "todi", "pelog", "ukrainian", "romani",
    "hungarian-major", "hungarian-minor", "persian", "neapolitan-major", "neapolitan-minor",
    "h-dim", "w-h-dim", "h-w-dim", "istrian", "prometheus", "harmonics", "tritone", "2semi-tri",
    "wholetone", "major-pentatonic", "minor-pentatonic", "hirajoshi1", "hirajoshi2", "hirajoshi3",
    "hirajoshi4", "hirajoshi5", "insen", "fourth", "dim-fifth", "perfect-fifth", "aug-fifth", "octave"
};

const module_spec stock[] = {
/* 0 */ { .name = "sv filter", .count = 4, .group = ZOIBPATCH_FILTER,
    .options = {
        { "lowpass output", 0, 2, (const char *const[]){ "on", "off" } },
        { "hipass output", 0, 2, (const char *const[]){ "off", "on" } },
        { "bandpass output", 0, 2, (const char *const[]){ "off", "on" } },
        { "freq change", 0, 2, (const char *const[]){ "smooth", "instant" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "frequency", 1, 1, 0, 0, {0}, Curve::Cutoff },
        { "resonance", 2, 1, 0, 0, {0}, Curve::Resonance },
        { "lowpass output", 3, 0, 1, 0, { 0x1ULL } },
        { "hipass output", 4, 0, 1, 0, { 0, 0x2ULL } },
        { "bandpass output", 5, 0, 1, 0, { 0, 0, 0x2ULL } },
        {0}
    }
},
/* 1 */ { .name = "audio input", .count = 1, .group = ZOIBPATCH_IO,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "stereo", "left", "right" } },
    },
    .ports = (const struct port_spec[]){
        { "pedal input L", 0, 0, 1, 0, { 0x3ULL } },
        { "pedal input R", 1, 0, 1, 0, { 0x5ULL } },
        {0}
    }
},
/* 2 */ { .name = "audio output", .count = 2, .group = ZOIBPATCH_IO,
    .options = {
        { "gain control", 0, 2, (const char *const[]){ "off", "on" } },
        { "channels", 0, 3, (const char *const[]){ "stereo", "left", "right" } },
    },
    .ports = (const struct port_spec[]){
        { "pedal output L", 0, 1, 1, 0, { 0, 0x3ULL } },
        { "pedal output R", 1, 1, 1, 0, { 0, 0x5ULL } },
        { "gain", 2, 1, 0, 54615, { 0x2ULL } },
        {0}
    }
},
/* 3 */ { .name = "aliaser", .count = 0, .group = ZOIBPATCH_NONLINEAR,
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "alias amount", 1, 1, 0, 32768, {0} },
        { "output", 2, 0, 1, 0, {0} },
        {0}
    }
},
/* 4 */ { .name = "sequencer", .count = 6, .group = ZOIBPATCH_CLOCK,
    .options = {
        { "steps per page", 3, 32, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32" } },
        { "# of pages", 0, 8, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8" } },
        { "# of tracks", 0, 8, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8" } },
        { "behaviour", 0, 3, (const char *const[]){ "loop", "one shot", "cv step" } },
        { "restart input", 0, 2, (const char *const[]){ "off", "on" } },
        { "key input", 0, 4, (const char *const[]){ "off", "selected", "increment", "active" } },
    },
    .ports = (const struct port_spec[]){
        { "", 0, 1, 0, 0, {0} },
        { "", 1, 1, 0, 0, { 0xfffffffeULL } },
        { "", 2, 1, 0, 0, { 0xfffffffcULL } },
        { "", 3, 1, 0, 0, { 0xfffffff8ULL } },
        { "", 4, 1, 0, 0, { 0xfffffff0ULL } },
        { "", 5, 1, 0, 0, { 0xffffffe0ULL } },
        { "", 6, 1, 0, 0, { 0xffffffc0ULL } },
        { "", 7, 1, 0, 0, { 0xffffff80ULL } },
        { "", 8, 1, 0, 0, { 0xffffff00ULL } },
        { "", 9, 1, 0, 0, { 0xfffffe00ULL } },
        { "", 10, 1, 0, 0, { 0xfffffc00ULL } },
        { "", 11, 1, 0, 0, { 0xfffff800ULL } },
        { "", 12, 1, 0, 0, { 0xfffff000ULL } },
        { "", 13, 1, 0, 0, { 0xffffe000ULL } },
        { "", 14, 1, 0, 0, { 0xffffc000ULL } },
        { "", 15, 1, 0, 0, { 0xffff8000ULL } },
        { "", 16, 1, 0, 0, { 0xffff0000ULL } },
        { "", 17, 1, 0, 0, { 0xfffe0000ULL } },
        { "", 18, 1, 0, 0, { 0xfffc0000ULL } },
        { "", 19, 1, 0, 0, { 0xfff80000ULL } },
        { "", 20, 1, 0, 0, { 0xfff00000ULL } },
        { "", 21, 1, 0, 0, { 0xffe00000ULL } },
        { "", 22, 1, 0, 0, { 0xffc00000ULL } },
        { "", 23, 1, 0, 0, { 0xff800000ULL } },
        { "", 24, 1, 0, 0, { 0xff000000ULL } },
        { "", 25, 1, 0, 0, { 0xfe000000ULL } },
        { "", 26, 1, 0, 0, { 0xfc000000ULL } },
        { "", 27, 1, 0, 0, { 0xf8000000ULL } },
        { "", 28, 1, 0, 0, { 0xf0000000ULL } },
        { "", 29, 1, 0, 0, { 0xe0000000ULL } },
        { "", 30, 1, 0, 0, { 0xc0000000ULL } },
        { "", 31, 1, 0, 0, { 0x80000000ULL } },
        { "cv step in", 32, 1, 0, 0, { 0, 0, 0, 0x4ULL } },
        { "gate in", 32, 1, 0, 0, { 0, 0, 0, 0x3ULL } },
        { "queue start", 33, 1, 0, 0, { 0, 0, 0, 0, 0x2ULL } },
        { "key input note", 42, 1, 0, 0, { 0, 0, 0, 0, 0, 0xeULL } },
        { "key input gate", 43, 1, 0, 0, { 0, 0, 0, 0, 0, 0xeULL } },
        { "", 34, 0, 0, 0, {0} },
        { "", 35, 0, 0, 0, { 0, 0, 0xfeULL } },
        { "", 36, 0, 0, 0, { 0, 0, 0xfcULL } },
        { "", 37, 0, 0, 0, { 0, 0, 0xf8ULL } },
        { "", 38, 0, 0, 0, { 0, 0, 0xf0ULL } },
        { "", 39, 0, 0, 0, { 0, 0, 0xe0ULL } },
        { "", 40, 0, 0, 0, { 0, 0, 0xc0ULL } },
        { "", 41, 0, 0, 0, { 0, 0, 0x80ULL } },
        {0}
    }
},
/* 5 */ { .name = "lfo", .count = 6, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "waveform", 0, 6, (const char *const[]){ "square", "sine", "triangle", "ramp", "sawtooth", "random" } },
        { "swing control", 0, 2, (const char *const[]){ "off", "on" } },
        { "output", 0, 2, (const char *const[]){ "0 to 1", "-1 to 1" } },
        { "input", 0, 3, (const char *const[]){ "cv", "tap", "linear cv" } },
        { "phase input", 0, 2, (const char *const[]){ "off", "on" } },
        { "phase reset", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "cv (linear)", 0, 1, 0, 13108, { 0, 0, 0, 0x4ULL }, Curve::LinearLfo },
        { "cv control", 0, 1, 0, 13108, { 0, 0, 0, 0x1ULL }, Curve::Lfo },
        { "tap control", 1, 1, 0, 0, { 0, 0, 0, 0x2ULL } },
        { "swing amount", 2, 1, 0, 32768, { 0, 0x2ULL } },
        { "phase input", 4, 1, 0, 32768, { 0, 0, 0, 0, 0x2ULL } },
        { "phase reset", 5, 1, 0, 0, { 0, 0, 0, 0, 0, 0x2ULL } },
        { "output", 3, 0, 0, 0, {0} },
        {0}
    }
},
/* 6 */ { .name = "adsr", .count = 7, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "retrigger input", 0, 2, (const char *const[]){ "off", "on" } },
        { "initial delay", 0, 2, (const char *const[]){ "off", "on" } },
        { "hold atk/dcy", 0, 2, (const char *const[]){ "off", "on" } },
        { "s+r", 0, 2, (const char *const[]){ "on", "off" } },
        { "immediate rel", 0, 2, (const char *const[]){ "on", "off" } },
        { "hold sus/rel", 0, 2, (const char *const[]){ "off", "on" } },
        { "time scale", 0, 2, (const char *const[]){ "exponent", "linear" } },
    },
    .ports = (const struct port_spec[]){
        { "gate input", 0, 1, 0, 0, {0} },
        { "retrigger", 1, 1, 0, 0, { 0x2ULL } },
        { "delay", 2, 1, 0, 0, { 0, 0x2ULL, 0, 0, 0, 0, 0x1ULL }, Curve::Time },
        { "delay", 2, 1, 0, 0, { 0, 0x2ULL, 0, 0, 0, 0, 0x2ULL }, Curve::LinearTime },
        { "attack", 3, 1, 0, 108, { 0, 0, 0, 0, 0, 0, 0x2ULL }, Curve::LinearTime },
        { "attack", 3, 1, 0, 26411, { 0, 0, 0, 0, 0, 0, 0x1ULL }, Curve::Time },
        { "hold atk dec", 4, 1, 0, 108, { 0, 0, 0x2ULL, 0, 0, 0, 0x2ULL }, Curve::LinearTime },
        { "hold atk dec", 4, 1, 0, 26411, { 0, 0, 0x2ULL, 0, 0, 0, 0x1ULL }, Curve::Time },
        { "decay", 5, 1, 0, 108, { 0, 0, 0, 0, 0, 0, 0x2ULL }, Curve::LinearTime },
        { "decay", 5, 1, 0, 26411, { 0, 0, 0, 0, 0, 0, 0x1ULL }, Curve::Time },
        { "sustain level", 6, 1, 0, 32768, { 0, 0, 0, 0x1ULL } },
        { "hold sus rel", 7, 1, 0, 108, { 0, 0, 0, 0x1ULL, 0, 0x2ULL, 0x2ULL }, Curve::LinearTime },
        { "hold sus rel", 7, 1, 0, 26411, { 0, 0, 0, 0x1ULL, 0, 0x2ULL, 0x1ULL }, Curve::Time },
        { "release", 8, 1, 0, 300, { 0, 0, 0, 0x1ULL, 0, 0, 0x2ULL }, Curve::LinearTime },
        { "release", 8, 1, 0, 32614, { 0, 0, 0, 0x1ULL, 0, 0, 0x1ULL }, Curve::Time },
        { "cv output", 9, 0, 0, 0, {0} },
        {0}
    }
},
/* 7 */ { .name = "vca", .count = 1, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "channels", 0, 2, (const char *const[]){ "1in->1out", "stereo" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, {0} },
        { "audio in2", 1, 1, 1, 0, { 0x2ULL } },
        { "level control", 2, 1, 0, 0, {0}, Curve::Level },
        { "audio out1", 3, 0, 1, 0, {0} },
        { "audio out2", 4, 0, 1, 0, { 0x2ULL } },
        {0}
    }
},
/* 8 */ { .name = "audio multiply", .count = 0, .group = ZOIBPATCH_ROUTING,
    .ports = (const struct port_spec[]){
        { "audio in 1", 0, 1, 1, 0, {0} },
        { "audio in 2", 1, 1, 1, 0, {0} },
        { "audio out", 2, 0, 1, 0, {0} },
        {0}
    }
},
/* 9 */ { .name = "bit crusher", .count = 1, .group = ZOIBPATCH_NONLINEAR,
    .options = {
        { "fractions", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "crushed bits", 1, 1, 0, 0, {0} },
        { "audio out", 2, 0, 1, 0, {0} },
        {0}
    }
},
/* 10 */ { .name = "sample and hold", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "track & hold", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "trigger", 1, 1, 0, 0, {0} },
        { "cv output", 2, 0, 0, 0, {0} },
        {0}
    }
},
/* 11 */ { .name = "od & distortion", .count = 1, .group = ZOIBPATCH_NONLINEAR,
    .options = {
        { "model", 0, 5, (const char *const[]){ "plexi", "germ", "classic", "pushed", "edgy" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "input gain", 1, 1, 0, 16383, {0}, Curve::OdIn },
        { "output gain", 3, 1, 0, 49149, {0}, Curve::DriveOut },
        { "audio out", 2, 0, 1, 0, {0} },
        {0}
    }
},
/* 12 */ { .name = "env follower", .count = 2, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "rise/fall time", 0, 2, (const char *const[]){ "off", "on" } },
        { "output scale", 0, 2, (const char *const[]){ "1og", "linear" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "rise time", 1, 1, 0, 13881, { 0x2ULL } },
        { "fall time", 2, 1, 0, 27407, { 0x2ULL } },
        { "cv output", 3, 0, 0, 0, {0} },
        {0}
    }
},
/* 13 */ { .name = "delay line", .count = 5, .group = ZOIBPATCH_DELAY,
    .options = {
        { "max time", 1, 6, (const char *const[]){ "100ms", "1s", "2s", "4s", "8s", "16s" } },
        { "tap tempo in", 0, 2, (const char *const[]){ "no", "yes" } },
        { "interpolation", 0, 2, (const char *const[]){ "on", "off" } },
        { "CV Input", 0, 2, (const char *const[]){ "exponent", "linear" } },
        { "smooth tap", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        // 0x4689a..0x469e6: exponential base even for linear CV. Range in samples.
        { "delay time", 1, 1, 0, 0, { 0x01, 1 }, { Curve::DelayLine,   4800 } },
        { "delay time", 1, 1, 0, 0, { 0x02, 1 }, { Curve::DelayLine,  48000 } },
        { "delay time", 1, 1, 0, 0, { 0x04, 1 }, { Curve::DelayLine,  96000 } },
        { "delay time", 1, 1, 0, 0, { 0x08, 1 }, { Curve::DelayLine, 192000 } },
        { "delay time", 1, 1, 0, 0, { 0x10, 1 }, { Curve::DelayLine, 384000 } },
        { "delay time", 1, 1, 0, 0, { 0x20, 1 }, { Curve::DelayLine, 768000 } },
        { "modulation in", 2, 1, 0, 0, { 0, 0x2ULL } },
        { "tap tempo in", 3, 1, 0, 0, { 0, 0x2ULL } },
        { "audio out", 4, 0, 1, 0, {0} },
        {0}
    }
},
/* 14 */ { .name = "oscillator", .count = 4, .group = ZOIBPATCH_PITCH,
    .options = {
        { "waveform", 0, 4, (const char *const[]){ "sine", "square", "triangle", "sawtooth" } },
        { "fm in", 0, 2, (const char *const[]){ "off", "on" } },
        { "duty cycle", 0, 2, (const char *const[]){ "off", "on" } },
        { "upsampling", 0, 2, (const char *const[]){ "none", "2X" } },
    },
    .ports = (const struct port_spec[]){
        { "frequency", 0, 1, 0, 0, {0}, Curve::Pitch },
        { "fm input", 1, 1, 1, 0, { 0, 0x2ULL } },
        { "duty cycle", 2, 1, 0, 32768, { 0, 0, 0x2ULL } },
        { "audio out", 3, 0, 1, 0, {0} },
        {0}
    }
},
/* 15 */ { .name = "pushbutton", .count = 2, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "action", 0, 2, (const char *const[]){ "momentary", "latching" } },
        { "normally", 0, 2, (const char *const[]){ "zero", "one" } },
    },
    .ports = (const struct port_spec[]){
        { "switch", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 16 */ { .name = "keyboard", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "# of notes", 0, 40, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40" } },
    },
    .ports = (const struct port_spec[]){
        { "note 1", 0, 1, 0, 21299, {0} },
        { "note 2", 1, 1, 0, 22391, { 0xfffffffffeULL } },
        { "note 3", 2, 1, 0, 23483, { 0xfffffffffcULL } },
        { "note 4", 3, 1, 0, 24029, { 0xfffffffff8ULL } },
        { "note 5", 4, 1, 0, 25122, { 0xfffffffff0ULL } },
        { "note 6", 5, 1, 0, 26214, { 0xffffffffe0ULL } },
        { "note 7", 6, 1, 0, 27306, { 0xffffffffc0ULL } },
        { "note 8", 7, 1, 0, 27852, { 0xffffffff80ULL } },
        { "note 9", 8, 1, 0, 28945, { 0xffffffff00ULL } },
        { "note 10", 9, 1, 0, 30037, { 0xfffffffe00ULL } },
        { "note 11", 10, 1, 0, 30583, { 0xfffffffc00ULL } },
        { "note 12", 11, 1, 0, 31675, { 0xfffffff800ULL } },
        { "note 13", 12, 1, 0, 32768, { 0xfffffff000ULL } },
        { "note 14", 13, 1, 0, 33860, { 0xffffffe000ULL } },
        { "note 15", 14, 1, 0, 34406, { 0xffffffc000ULL } },
        { "note 16", 15, 1, 0, 35498, { 0xffffff8000ULL } },
        { "note 17", 16, 1, 0, 36590, { 0xffffff0000ULL } },
        { "note 18", 17, 1, 0, 37137, { 0xfffffe0000ULL } },
        { "note 19", 18, 1, 0, 38229, { 0xfffffc0000ULL } },
        { "note 20", 19, 1, 0, 39321, { 0xfffff80000ULL } },
        { "note 21", 20, 1, 0, 40413, { 0xfffff00000ULL } },
        { "note 22", 21, 1, 0, 40960, { 0xffffe00000ULL } },
        { "note 23", 22, 1, 0, 42052, { 0xffffc00000ULL } },
        { "note 24", 23, 1, 0, 43144, { 0xffff800000ULL } },
        { "note 25", 24, 1, 0, 43690, { 0xffff000000ULL } },
        { "note 26", 28, 1, 0, 44782, { 0xfffe000000ULL } },
        { "note 27", 29, 1, 0, 45875, { 0xfffc000000ULL } },
        { "note 28", 30, 1, 0, 46967, { 0xfff8000000ULL } },
        { "note 29", 31, 1, 0, 47513, { 0xfff0000000ULL } },
        { "note 30", 32, 1, 0, 48605, { 0xffe0000000ULL } },
        { "note 31", 33, 1, 0, 49698, { 0xffc0000000ULL } },
        { "note 32", 34, 1, 0, 50244, { 0xff80000000ULL } },
        { "note 33", 35, 1, 0, 51336, { 0xff00000000ULL } },
        { "note 34", 36, 1, 0, 52428, { 0xfe00000000ULL } },
        { "note 35", 37, 1, 0, 53521, { 0xfc00000000ULL } },
        { "note 36", 38, 1, 0, 54067, { 0xf800000000ULL } },
        { "note 37", 39, 1, 0, 55159, { 0xf000000000ULL } },
        { "note 38", 40, 1, 0, 56251, { 0xe000000000ULL } },
        { "note 39", 41, 1, 0, 56797, { 0xc000000000ULL } },
        { "note 40", 42, 1, 0, 57890, { 0x8000000000ULL } },
        { "note out ", 25, 0, 0, 0, {0} },
        { "gate out", 26, 0, 0, 0, {0} },
        { "trigger out", 27, 0, 0, 0, {0} },
        {0}
    }
},
/* 17 */ { .name = "cv invert", .count = 0, .group = ZOIBPATCH_CONTROL,
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "cv output", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 18 */ { .name = "steps", .count = 0, .group = ZOIBPATCH_CONTROL,
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "quant steps", 1, 1, 0, 0, {0} },
        { "cv output", 2, 0, 0, 0, {0} },
        {0}
    }
},
/* 19 */ { .name = "slew limiter", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "control", 0, 2, (const char *const[]){ "linked", "separate" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "slew rate", 1, 1, 0, 46812, { 0x1ULL }, Curve::Slew },
        { "rising lag", 2, 1, 0, 46812, { 0x2ULL }, Curve::Slew },
        { "falling lag", 3, 1, 0, 46812, { 0x2ULL }, Curve::Slew },
        { "cv output", 4, 0, 0, 0, {0} },
        {0}
    }
},
/* 20 */ { .name = "midi notes in", .count = 8, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
        { "# of outputs", 0, 8, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8" } },
        { "priority", 0, 5, (const char *const[]){ "newest", "oldest", "lowest", "highest", "RoundRobin" } },
        { "greedy", 0, 2, (const char *const[]){ "no", "yes" } },
        { "velocity output", 0, 2, (const char *const[]){ "off", "on" } },
        { "low note", 0, 128, (const char *const[]){ "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40", "41", "42", "43", "44", "45", "46", "47", "48", "49", "50", "51", "52", "53", "54", "55", "56", "57", "58", "59", "60", "61", "62", "63", "64", "65", "66", "67", "68", "69", "70", "71", "72", "73", "74", "75", "76", "77", "78", "79", "80", "81", "82", "83", "84", "85", "86", "87", "88", "89", "90", "91", "92", "93", "94", "95", "96", "97", "98", "99", "100", "101", "102", "103", "104", "105", "106", "107", "108", "109", "110", "111", "112", "113", "114", "115", "116", "117", "118", "119", "120", "121", "122", "123", "124", "125", "126", "127" } },
        { "high note", 0, 128, (const char *const[]){ "127", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40", "41", "42", "43", "44", "45", "46", "47", "48", "49", "50", "51", "52", "53", "54", "55", "56", "57", "58", "59", "60", "61", "62", "63", "64", "65", "66", "67", "68", "69", "70", "71", "72", "73", "74", "75", "76", "77", "78", "79", "80", "81", "82", "83", "84", "85", "86", "87", "88", "89", "90", "91", "92", "93", "94", "95", "96", "97", "98", "99", "100", "101", "102", "103", "104", "105", "106", "107", "108", "109", "110", "111", "112", "113", "114", "115", "116", "117", "118", "119", "120", "121", "122", "123", "124", "125", "126" } },
        { "trigger pulse", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "note out", 0, 0, 0, 0, {0} },
        { "gate out", 1, 0, 0, 0, {0} },
        { "velocity out", 2, 0, 0, 0, { 0, 0, 0, 0, 0x2ULL } },
        { "trigger out", 3, 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0x2ULL } },
        { "note out", 4, 0, 0, 0, { 0, 0xfeULL } },
        { "gate out", 5, 0, 0, 0, { 0, 0xfeULL } },
        { "velocity out", 6, 0, 0, 0, { 0, 0xfeULL, 0, 0, 0x2ULL } },
        { "trigger out", 7, 0, 0, 0, { 0, 0xfeULL, 0, 0, 0, 0, 0, 0x2ULL } },
        { "note out", 8, 0, 0, 0, { 0, 0xfcULL } },
        { "gate out", 9, 0, 0, 0, { 0, 0xfcULL } },
        { "velocity out", 10, 0, 0, 0, { 0, 0xfcULL, 0, 0, 0x2ULL } },
        { "trigger out", 11, 0, 0, 0, { 0, 0xfcULL, 0, 0, 0, 0, 0, 0x2ULL } },
        { "note out", 12, 0, 0, 0, { 0, 0xf8ULL } },
        { "gate out", 13, 0, 0, 0, { 0, 0xf8ULL } },
        { "velocity out", 14, 0, 0, 0, { 0, 0xf8ULL, 0, 0, 0x2ULL } },
        { "trigger out", 15, 0, 0, 0, { 0, 0xf8ULL, 0, 0, 0, 0, 0, 0x2ULL } },
        { "note out", 16, 0, 0, 0, { 0, 0xf0ULL } },
        { "gate out", 17, 0, 0, 0, { 0, 0xf0ULL } },
        { "velocity out", 18, 0, 0, 0, { 0, 0xf0ULL, 0, 0, 0x2ULL } },
        { "trigger out", 19, 0, 0, 0, { 0, 0xf0ULL, 0, 0, 0, 0, 0, 0x2ULL } },
        { "note out", 20, 0, 0, 0, { 0, 0xe0ULL } },
        { "gate out", 21, 0, 0, 0, { 0, 0xe0ULL } },
        { "velocity out", 22, 0, 0, 0, { 0, 0xe0ULL, 0, 0, 0x2ULL } },
        { "trigger out", 23, 0, 0, 0, { 0, 0xe0ULL, 0, 0, 0, 0, 0, 0x2ULL } },
        { "note out", 24, 0, 0, 0, { 0, 0xc0ULL } },
        { "gate out", 25, 0, 0, 0, { 0, 0xc0ULL } },
        { "velocity out", 26, 0, 0, 0, { 0, 0xc0ULL, 0, 0, 0x2ULL } },
        { "trigger out", 27, 0, 0, 0, { 0, 0xc0ULL, 0, 0, 0, 0, 0, 0x2ULL } },
        { "note out", 28, 0, 0, 0, { 0, 0x80ULL } },
        { "gate out", 29, 0, 0, 0, { 0, 0x80ULL } },
        { "velocity out", 30, 0, 0, 0, { 0, 0x80ULL, 0, 0, 0x2ULL } },
        { "trigger out", 31, 0, 0, 0, { 0, 0x80ULL, 0, 0, 0, 0, 0, 0x2ULL } },
        {0}
    }
},
/* 21 */ { .name = "midi cc in", .count = 3, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
        { "controller", 0, 128, (const char *const[]){ "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40", "41", "42", "43", "44", "45", "46", "47", "48", "49", "50", "51", "52", "53", "54", "55", "56", "57", "58", "59", "60", "61", "62", "63", "64", "65", "66", "67", "68", "69", "70", "71", "72", "73", "74", "75", "76", "77", "78", "79", "80", "81", "82", "83", "84", "85", "86", "87", "88", "89", "90", "91", "92", "93", "94", "95", "96", "97", "98", "99", "100", "101", "102", "103", "104", "105", "106", "107", "108", "109", "110", "111", "112", "113", "114", "115", "116", "117", "118", "119", "120", "121", "122", "123", "124", "125", "126", "127" } },
        { "output", 0, 2, (const char *const[]){ "0 to 1", "-1 to 1" } },
    },
    .ports = (const struct port_spec[]){
        { "cc value", 0, 0, 0, 0, {0} },
        {0}
    }
},
/* 22 */ { .name = "multiplier", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "num inputs", 0, 7, (const char *const[]){ "2", "3", "4", "5", "6", "7", "8" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "cv input", 1, 1, 0, 0, {0} },
        { "cv input", 2, 1, 0, 0, { 0x7eULL } },
        { "cv input", 3, 1, 0, 0, { 0x7cULL } },
        { "cv input", 4, 1, 0, 0, { 0x78ULL } },
        { "cv input", 5, 1, 0, 0, { 0x70ULL } },
        { "cv input", 6, 1, 0, 0, { 0x60ULL } },
        { "cv input", 7, 1, 0, 0, { 0x40ULL } },
        { "cv output", 8, 0, 0, 0, {0} },
        {0}
    }
},
/* 23 */ { .name = "compressor", .count = 5, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "attack ctrl", 0, 2, (const char *const[]){ "off", "on" } },
        { "release ctrl", 0, 2, (const char *const[]){ "off", "on" } },
        { "ratio ctrl", 0, 2, (const char *const[]){ "off", "on" } },
        { "channels", 0, 2, (const char *const[]){ "1in->1out", "stereo" } },
        { "sidechain", 0, 2, (const char *const[]){ "internal", "external" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0, 0, 0, 0x1ULL } },
        { "audio inL", 0, 1, 1, 0, { 0, 0, 0, 0x2ULL } },
        { "audio inR", 1, 1, 1, 0, { 0, 0, 0, 0x2ULL } },
        { "threshold", 2, 1, 0, 32768, {0} },
        { "attack", 3, 1, 0, 32768, { 0x2ULL } },
        { "release", 4, 1, 0, 32768, { 0, 0x2ULL } },
        { "ratio", 5, 1, 0, 13107, { 0, 0, 0x2ULL } },
        { "sidechain in", 8, 1, 1, 0, { 0, 0, 0, 0, 0x2ULL } },
        { "audio out", 6, 0, 1, 0, { 0, 0, 0, 0x1ULL } },
        { "audio outL", 6, 0, 1, 0, { 0, 0, 0, 0x2ULL } },
        { "audio outR", 7, 0, 1, 0, { 0, 0, 0, 0x2ULL } },
        {0}
    }
},
/* 24 */ { .name = "multi-filter", .count = 1, .group = ZOIBPATCH_FILTER,
    .options = {
        { "type", 0, 6, (const char *const[]){ "low-pass", "hi shelf", "bell", "high-pass", "low shelf", "band-pass" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "gain", 1, 1, 0, 32767, { 0x16ULL }, Curve::EqGain },
        { "frequency", 2, 1, 0, 32767, {0}, Curve::Filter },
        { "q", 3, 1, 0, 18350, {0}, Curve::FilterQ },
        { "audio out", 4, 0, 1, 0, {0} },
        {0}
    }
},
/* 25 */ { .name = "plate reverb", .count = 0, .group = ZOIBPATCH_REVERB,
    .ports = (const struct port_spec[]){
        { "audio inL", 0, 1, 1, 0, {0} },
        { "audio inR", 1, 1, 1, 0, {0} },
        { "decay time", 3, 1, 0, 32767, {0} },
        { "low eq", 6, 1, 0, 32767, {0} },
        { "high eq", 7, 1, 0, 32767, {0} },
        { "mix", 2, 1, 0, 32768, {0} },
        { "audio outL", 4, 0, 1, 0, {0} },
        { "audio outR", 5, 0, 1, 0, {0} },
        {0}
    }
},
/* 26 */ { .name = "buffer delay", .count = 1, .group = ZOIBPATCH_DELAY,
    .options = {
        { "buffers", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "audio out", 1, 0, 1, 0, {0} },
        {0}
    }
},
/* 27 */ { .name = "all-pass filter", .count = 1, .group = ZOIBPATCH_FILTER,
    .options = {
        { "# of poles", 0, 8, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "filter gain", 1, 1, 0, 0, {0} },
        { "audio out", 2, 0, 1, 0, {0} },
        {0}
    }
},
/* 28 */ { .name = "quantizer", .count = 2, .group = ZOIBPATCH_PITCH,
    .options = {
        { "scale/key jacks", 0, 2, (const char *const[]){ "no", "yes" } },
        { "scales", 0, 2, (const char *const[]){ "basic", "extended" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0}, Curve::Interval },
        { "key", 3, 1, 0, 0, { 0x2ULL }, Curve::Choice, keys },
        { "scale", 2, 1, 0, 0, { 0x2ULL, 0x1ULL }, Curve::Choice, {scales, 5} },
        { "scale", 2, 1, 0, 0, { 0x2ULL, 0x2ULL }, Curve::Choice, scales },
        { "quantized out", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 29 */ { .name = "phaser", .count = 3, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "control", 0, 3, (const char *const[]){ "rate", "tap tempo", "cv direct" } },
        { "number of stages", 0, 6, (const char *const[]){ "4", "2", "3", "1", "6", "8" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0x3ULL } },
        { "audio inL", 0, 1, 1, 0, { 0x4ULL } },
        { "audio inR", 1, 1, 1, 0, { 0x4ULL } },
        { "rate", 3, 1, 0, 6554, { 0, 0x1ULL } },
        { "tap tempo in", 7, 1, 0, 0, { 0, 0x2ULL } },
        { "direct", 8, 1, 0, 0, { 0, 0x4ULL } },
        { "resonance", 4, 1, 0, 0, {0} },
        { "width", 9, 1, 0, 45875, {0} },
        { "mix", 2, 1, 0, 32768, {0} },
        { "audio out", 5, 0, 1, 0, { 0x1ULL } },
        { "audio outL", 5, 0, 1, 0, { 0x6ULL } },
        { "audio outR", 6, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 30 */ { .name = "looper", .count = 8, .group = ZOIBPATCH_DELAY,
    .options = {
        { "max rec time", 0, 6, (const char *const[]){ "1s", "2s", "4s", "8s", "16s", "32s" } },
        { "length edit", 0, 2, (const char *const[]){ "off", "on" } },
        { "playback", 0, 2, (const char *const[]){ "once", "loop" } },
        { "length", 0, 2, (const char *const[]){ "fixed", "pre-speed" } },
        { "hear while rec", 0, 2, (const char *const[]){ "no", "yes" } },
        { "play reverse", 0, 2, (const char *const[]){ "no", "yes" } },
        { "overdub", 0, 2, (const char *const[]){ "no", "yes" } },
        { "stop/play but", 0, 2, (const char *const[]){ "no", "yes" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "record", 1, 1, 0, 0, {0} },
        { "restart playback", 2, 1, 0, 0, {0} },
        { "stop/play", 9, 1, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0x2ULL } },
        { "speed/pitch", 3, 1, 0, 32767, {0} },
        { "start position", 4, 1, 0, 0, { 0, 0x2ULL } },
        { "loop length", 5, 1, 0, 65535, { 0, 0x2ULL } },
        { "reverse playback", 7, 1, 0, 0, { 0, 0, 0, 0, 0, 0x2ULL } },
        { "reset", 8, 1, 0, 0, { 0, 0, 0, 0, 0, 0, 0x2ULL } },
        { "audio out", 6, 0, 1, 0, {0} },
        {0}
    }
},
/* 31 */ { .name = "in switch", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "# of inputs", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input 1", 0, 1, 0, 0, {0} },
        { "cv input 2", 1, 1, 0, 0, { 0xfffeULL } },
        { "cv input 3", 2, 1, 0, 0, { 0xfffcULL } },
        { "cv input 4", 3, 1, 0, 0, { 0xfff8ULL } },
        { "cv input 5", 4, 1, 0, 0, { 0xfff0ULL } },
        { "cv input 6", 5, 1, 0, 0, { 0xffe0ULL } },
        { "cv input 7", 6, 1, 0, 0, { 0xffc0ULL } },
        { "cv input 8", 7, 1, 0, 0, { 0xff80ULL } },
        { "cv input 9", 8, 1, 0, 0, { 0xff00ULL } },
        { "cv input 10", 9, 1, 0, 0, { 0xfe00ULL } },
        { "cv input 11", 10, 1, 0, 0, { 0xfc00ULL } },
        { "cv input 12", 11, 1, 0, 0, { 0xf800ULL } },
        { "cv input 13", 12, 1, 0, 0, { 0xf000ULL } },
        { "cv input 14", 13, 1, 0, 0, { 0xe000ULL } },
        { "cv input 15", 14, 1, 0, 0, { 0xc000ULL } },
        { "cv input 16", 15, 1, 0, 0, { 0x8000ULL } },
        { "input select", 16, 1, 0, 0, {0} },
        { "cv output", 17, 0, 0, 0, {0} },
        {0}
    }
},
/* 32 */ { .name = "out switch", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "# of outputs", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "output select", 1, 1, 0, 0, {0} },
        { "cv output 1", 2, 0, 0, 0, {0} },
        { "cv output 2", 3, 0, 0, 0, { 0xfffeULL } },
        { "cv output 3", 4, 0, 0, 0, { 0xfffcULL } },
        { "cv output 4", 5, 0, 0, 0, { 0xfff8ULL } },
        { "cv output 5", 6, 0, 0, 0, { 0xfff0ULL } },
        { "cv output 6", 7, 0, 0, 0, { 0xffe0ULL } },
        { "cv output 7", 8, 0, 0, 0, { 0xffc0ULL } },
        { "cv output 8", 9, 0, 0, 0, { 0xff80ULL } },
        { "cv output 9", 10, 0, 0, 0, { 0xff00ULL } },
        { "cv output 10", 11, 0, 0, 0, { 0xfe00ULL } },
        { "cv output 11", 12, 0, 0, 0, { 0xfc00ULL } },
        { "cv output 12", 13, 0, 0, 0, { 0xf800ULL } },
        { "cv output 13", 14, 0, 0, 0, { 0xf000ULL } },
        { "cv output 14", 15, 0, 0, 0, { 0xe000ULL } },
        { "cv output 15", 16, 0, 0, 0, { 0xc000ULL } },
        { "cv output 16", 17, 0, 0, 0, { 0x8000ULL } },
        {0}
    }
},
/* 33 */ { .name = "audio in switch", .count = 2, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "# of inputs", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
        { "fades", 0, 2, (const char *const[]){ "on", "off" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in 1", 0, 1, 1, 0, {0} },
        { "audio in 2", 1, 1, 1, 0, { 0xfffeULL } },
        { "audio in 3", 2, 1, 1, 0, { 0xfffcULL } },
        { "audio in 4", 3, 1, 1, 0, { 0xfff8ULL } },
        { "audio in 5", 4, 1, 1, 0, { 0xfff0ULL } },
        { "audio in 6", 5, 1, 1, 0, { 0xffe0ULL } },
        { "audio in 7", 6, 1, 1, 0, { 0xffc0ULL } },
        { "audio in 8", 7, 1, 1, 0, { 0xff80ULL } },
        { "audio in 9", 8, 1, 1, 0, { 0xff00ULL } },
        { "audio in 10", 9, 1, 1, 0, { 0xfe00ULL } },
        { "audio in 11", 10, 1, 1, 0, { 0xfc00ULL } },
        { "audio in 12", 11, 1, 1, 0, { 0xf800ULL } },
        { "audio in 13", 12, 1, 1, 0, { 0xf000ULL } },
        { "audio in 14", 13, 1, 1, 0, { 0xe000ULL } },
        { "audio in 15", 14, 1, 1, 0, { 0xc000ULL } },
        { "audio in 16", 15, 1, 1, 0, { 0x8000ULL } },
        { "in select", 16, 1, 0, 0, {0} },
        { "audio out", 17, 0, 1, 0, {0} },
        {0}
    }
},
/* 34 */ { .name = "audio out swtch", .count = 2, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "# of outputs", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
        { "fades", 0, 2, (const char *const[]){ "on", "off" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "out select", 1, 1, 0, 0, {0} },
        { "audio out 1", 2, 0, 1, 0, {0} },
        { "audio out 2", 3, 0, 1, 0, { 0xfffeULL } },
        { "audio out 3", 4, 0, 1, 0, { 0xfffcULL } },
        { "audio out 4", 5, 0, 1, 0, { 0xfff8ULL } },
        { "audio out 5", 6, 0, 1, 0, { 0xfff0ULL } },
        { "audio out 6", 7, 0, 1, 0, { 0xffe0ULL } },
        { "audio out 7", 8, 0, 1, 0, { 0xffc0ULL } },
        { "audio out 8", 9, 0, 1, 0, { 0xff80ULL } },
        { "audio out 9", 10, 0, 1, 0, { 0xff00ULL } },
        { "audio out 10", 11, 0, 1, 0, { 0xfe00ULL } },
        { "audio out 11", 12, 0, 1, 0, { 0xfc00ULL } },
        { "audio out 12", 13, 0, 1, 0, { 0xf800ULL } },
        { "audio out 13", 14, 0, 1, 0, { 0xf000ULL } },
        { "audio out 14", 15, 0, 1, 0, { 0xe000ULL } },
        { "audio out 15", 16, 0, 1, 0, { 0xc000ULL } },
        { "audio out 16", 17, 0, 1, 0, { 0x8000ULL } },
        {0}
    }
},
/* 35 */ { .name = "midi pressure in", .count = 1, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "channel pressure", 0, 0, 0, 0, {0} },
        {0}
    }
},
/* 36 */ { .name = "onset detector", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "sensitivity", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "sensitivity", 1, 1, 0, 32768, { 0x2ULL } },
        { "cv output", 2, 0, 0, 0, {0} },
        {0}
    }
},
/* 37 */ { .name = "rhythm", .count = 1, .group = ZOIBPATCH_CLOCK,
    .options = {
        { "done ctl", 0, 2, (const char *const[]){ "on", "off" } },
    },
    .ports = (const struct port_spec[]){
        { "rec start-stop", 0, 1, 0, 0, {0} },
        { "rhythm in", 1, 1, 0, 0, {0} },
        { "play", 2, 1, 0, 0, {0} },
        { "play done", 3, 0, 0, 0, { 0x1ULL } },
        { "rhythm out", 4, 0, 0, 0, {0} },
        {0}
    }
},
/* 38 */ { .name = "noise", .count = 0, .group = ZOIBPATCH_PITCH,
    .ports = (const struct port_spec[]){
        { "audio out", 0, 0, 1, 0, {0} },
        {0}
    }
},
/* 39 */ { .name = "random", .count = 2, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "output", 0, 2, (const char *const[]){ "0 to 1", "-1 to 1" } },
        { "new val on trig", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "trigger in", 0, 1, 0, 0, { 0, 0x2ULL } },
        { "cv output", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 40 */ { .name = "gate", .count = 4, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "attack ctrl", 0, 2, (const char *const[]){ "off", "on" } },
        { "release ctrl", 0, 2, (const char *const[]){ "off", "on" } },
        { "channels", 0, 2, (const char *const[]){ "1in->1out", "stereo" } },
        { "sidechain", 0, 2, (const char *const[]){ "internal", "external" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0, 0, 0x1ULL } },
        { "audio inL", 0, 1, 1, 0, { 0, 0, 0x2ULL } },
        { "audio inR", 1, 1, 1, 0, { 0, 0, 0x2ULL } },
        { "threshold", 2, 1, 0, 6, {0} },
        { "attack", 3, 1, 0, 32768, { 0x2ULL } },
        { "release", 4, 1, 0, 32768, { 0, 0x2ULL } },
        { "sidechain in", 7, 1, 1, 0, { 0, 0, 0, 0x2ULL } },
        { "audio out", 5, 0, 1, 0, { 0, 0, 0x1ULL } },
        { "audio outL", 5, 0, 1, 0, { 0, 0, 0x2ULL } },
        { "audio outR", 6, 0, 1, 0, { 0, 0, 0x2ULL } },
        {0}
    }
},
/* 41 */ { .name = "tremolo", .count = 3, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "control", 0, 3, (const char *const[]){ "rate", "tap tempo", "cv direct" } },
        { "waveform", 0, 5, (const char *const[]){ "fender'ish", "vox'ish", "triangle", "sine", "square" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0x3ULL } },
        { "audio inL", 0, 1, 1, 0, { 0x4ULL } },
        { "audio inR", 1, 1, 1, 0, { 0x4ULL } },
        { "rate", 2, 1, 0, 32768, { 0, 0x1ULL } },
        { "tap tempo in", 3, 1, 0, 0, { 0, 0x2ULL } },
        { "direct", 7, 1, 0, 0, { 0, 0x4ULL } },
        { "depth", 4, 1, 0, 38666, {0} },
        { "audio out", 5, 0, 1, 0, { 0x1ULL } },
        { "audio outL", 5, 0, 1, 0, { 0x6ULL } },
        { "audio outR", 6, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 42 */ { .name = "tone control", .count = 2, .group = ZOIBPATCH_FILTER,
    .options = {
        { "channels", 0, 2, (const char *const[]){ "1in->1out", "stereo" } },
        { "num mid bands", 0, 2, (const char *const[]){ "1", "2" } },
    },
    .ports = (const struct port_spec[]){
        { "aud in L", 0, 1, 1, 0, {0} },
        { "aud in R", 1, 1, 1, 0, { 0x2ULL } },
        { "low shelf", 2, 1, 0, 32767, {0} },
        { "mid gain 1", 3, 1, 0, 32767, {0} },
        { "mid frequency 1", 4, 1, 0, 32767, {0} },
        { "mid gain 2", 5, 1, 0, 32767, { 0, 0x2ULL } },
        { "mid frequency 2", 6, 1, 0, 32767, { 0, 0x2ULL } },
        { "high shelf", 7, 1, 0, 32767, {0} },
        { "audio outL", 8, 0, 1, 0, {0} },
        { "audio outR", 9, 0, 1, 0, { 0x2ULL } },
        {0}
    }
},
/* 43 */ { .name = "delay w/mod", .count = 4, .group = ZOIBPATCH_DELAY,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "control", 0, 2, (const char *const[]){ "rate", "tap tempo" } },
        { "type", 0, 4, (const char *const[]){ "clean", "tape", "old tape", "bbd" } },
        { "tap ratio", 0, 10, (const char *const[]){ "1:1", "2:3", "1:2", "1:3", "3:8", "1:4", "3:16", "1:8", "1:16", "1:32" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0x3ULL } },
        { "audio in1", 0, 1, 1, 0, { 0x4ULL } },
        { "audio in2", 1, 1, 1, 0, { 0x4ULL } },
        { "delay time", 4, 1, 0, 32768, { 0, 0x1ULL }, Curve::Echo },
        { "tap tempo in", 5, 1, 0, 0, { 0, 0x2ULL } },
        { "feedback", 3, 1, 0, 22937, {0}, Curve::Level },
        { "mod rate", 6, 1, 0, 16384, {0}, Curve::Lfo },
        { "mod depth", 7, 1, 0, 13107, {0} },
        { "mix", 2, 1, 0, 13107, {0} },
        { "audio out", 8, 0, 1, 0, { 0x1ULL } },
        { "audio out1", 8, 0, 1, 0, { 0x6ULL } },
        { "audio out2", 9, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 44 */ { .name = "stompswitch", .count = 3, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "stompswitch", 0, 4, (const char *const[]){ "left", "middle", "right", "ext" } },
        { "action", 0, 2, (const char *const[]){ "momentary", "latching" } },
        { "normally", 0, 2, (const char *const[]){ "zero", "one" } },
    },
    .ports = (const struct port_spec[]){
        { "cv output", 0, 0, 0, 0, {0} },
        {0}
    }
},
/* 45 */ { .name = "value", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "output", 0, 2, (const char *const[]){ "0 to 1", "-1 to 1" } },
    },
    .ports = (const struct port_spec[]){
        { "number", 0, 1, 0, 0, {0} },
        { "cv output", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 46 */ { .name = "cv delay", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "CV Input", 0, 2, (const char *const[]){ "exponent", "linear" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "delay time", 1, 1, 0, 0, {0}, Curve::Time },
        { "cv output", 2, 0, 0, 0, {0} },
        {0}
    }
},
/* 47 */ { .name = "cv loop", .count = 2, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "max rec time", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
        { "length edit", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "record", 1, 1, 0, 0, {0} },
        { "play", 2, 1, 0, 0, {0} },
        { "playback speed", 3, 1, 0, 32767, {0} },
        { "start position", 4, 1, 0, 0, { 0, 0x2ULL } },
        { "stop position", 5, 1, 0, 65535, { 0, 0x2ULL } },
        { "restart loop", 6, 1, 0, 0, {0} },
        { "cv output", 7, 0, 0, 0, {0} },
        {0}
    }
},
/* 48 */ { .name = "cv filter", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "control", 0, 2, (const char *const[]){ "linked", "separate" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "time constant", 1, 1, 0, 0, { 0x1ULL } },
        { "rise constant", 3, 1, 0, 0, { 0x2ULL } },
        { "fall constant", 4, 1, 0, 0, { 0x2ULL } },
        { "cv output", 2, 0, 0, 0, {0} },
        {0}
    }
},
/* 49 */ { .name = "clock divider", .count = 2, .group = ZOIBPATCH_CLOCK,
    .options = {
        { "output", 0, 2, (const char *const[]){ "-1 to 1", "0 to 1" } },
        { "input", 0, 2, (const char *const[]){ "tap", "cv control" } },
    },
    .ports = (const struct port_spec[]){
        { "input", 0, 1, 0, 0, {0} },
        { "reset switch", 1, 1, 0, 0, {0} },
        { "dividend", 4, 1, 0, 0, {0} },
        { "divisor", 5, 1, 0, 0, {0} },
        { "output", 3, 0, 0, 0, {0} },
        {0}
    }
},
/* 50 */ { .name = "comparator", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "output", 0, 2, (const char *const[]){ "0 to 1", "-1 to 1" } },
    },
    .ports = (const struct port_spec[]){
        { "positive input", 0, 1, 0, 0, {0} },
        { "negative input", 1, 1, 0, 0, {0} },
        { "cv output", 2, 0, 0, 0, {0} },
        {0}
    }
},
/* 51 */ { .name = "cv rectify", .count = 0, .group = ZOIBPATCH_CONTROL,
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "cv output", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 52 */ { .name = "trigger", .count = 0, .group = ZOIBPATCH_CONTROL,
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "cv output", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 53 */ { .name = "stereo spread", .count = 1, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "method", 0, 2, (const char *const[]){ "Mid-Side", "Haas" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, {0} },
        { "audio in2", 1, 1, 1, 0, { 0x1ULL } },
        { "side gain", 2, 1, 0, 43693, { 0x1ULL } },
        { "delay time", 3, 1, 0, 32768, { 0x2ULL } },
        { "audio out1", 4, 0, 1, 0, {0} },
        { "audio out2", 5, 0, 1, 0, {0} },
        {0}
    }
},
/* 54 */ { .name = "cport exp/cv in", .count = 1, .group = ZOIBPATCH_IO,
    .options = {
        { "output", 0, 2, (const char *const[]){ "0 to 1", "-1 to 1" } },
    },
    .ports = (const struct port_spec[]){
        { "cv output", 0, 0, 0, 0, {0} },
        {0}
    }
},
/* 55 */ { .name = "cport cv out", .count = 1, .group = ZOIBPATCH_IO,
    .options = {
        { "input range", 0, 2, (const char *const[]){ "0 to 1", "-1 to 1" } },
    },
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        {0}
    }
},
/* 56 */ { .name = "ui button", .count = 2, .group = ZOIBPATCH_DISPLAY,
    .options = {
        { "cv output", 0, 2, (const char *const[]){ "disabled", "enabled" } },
        { "range", 1, 2, (const char *const[]){ "basic", "extended" } },
    },
    .ports = (const struct port_spec[]){
        { "in", 0, 1, 0, 0, {0} },
        { "cv output", 1, 0, 0, 0, { 0x2ULL } },
        {0}
    }
},
/* 57 */ { .name = "audio panner", .count = 2, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "channels", 0, 2, (const char *const[]){ "1in->2out", "stereo" } },
        { "pan type", 0, 3, (const char *const[]){ "equal pwr", "linear", "-4.5 dB" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, {0} },
        { "audio in2", 1, 1, 1, 0, { 0x2ULL } },
        { "pan control", 2, 1, 0, 32768, {0} },
        { "audio out1", 3, 0, 1, 0, {0} },
        { "audio out2", 4, 0, 1, 0, {0} },
        {0}
    }
},
/* 58 */ { .name = "pitch detector", .count = 0, .group = ZOIBPATCH_PITCH,
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, {0} },
        { "pitch out", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 59 */ { .name = "pitch shifter", .count = 0, .group = ZOIBPATCH_PITCH,
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "pitch shift", 1, 1, 0, 32768, {0} },
        { "audio out", 2, 0, 1, 0, {0} },
        {0}
    }
},
/* 60 */ { .name = "midi note out", .count = 2, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
        { "velocity output", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "note in", 0, 1, 0, 0, {0} },
        { "gate in", 1, 1, 0, 0, {0} },
        { "velocity out", 2, 1, 0, 0, { 0, 0x2ULL } },
        {0}
    }
},
/* 61 */ { .name = "midi cc out", .count = 2, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
        { "controller", 0, 128, (const char *const[]){ "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40", "41", "42", "43", "44", "45", "46", "47", "48", "49", "50", "51", "52", "53", "54", "55", "56", "57", "58", "59", "60", "61", "62", "63", "64", "65", "66", "67", "68", "69", "70", "71", "72", "73", "74", "75", "76", "77", "78", "79", "80", "81", "82", "83", "84", "85", "86", "87", "88", "89", "90", "91", "92", "93", "94", "95", "96", "97", "98", "99", "100", "101", "102", "103", "104", "105", "106", "107", "108", "109", "110", "111", "112", "113", "114", "115", "116", "117", "118", "119", "120", "121", "122", "123", "124", "125", "126", "127" } },
    },
    .ports = (const struct port_spec[]){
        { "cc out", 0, 1, 0, 0, {0} },
        {0}
    }
},
/* 62 */ { .name = "midi pc out", .count = 1, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "pc out", 0, 1, 0, 0, {0} },
        { "trigger in", 1, 1, 0, 0, {0} },
        {0}
    }
},
/* 63 */ { .name = "bit Modulator", .count = 1, .group = ZOIBPATCH_NONLINEAR,
    .options = {
        { "type", 0, 3, (const char *const[]){ "xor", "and", "or" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in 1", 0, 1, 1, 0, {0} },
        { "audio in 2", 1, 1, 1, 0, {0} },
        { "audio out", 2, 0, 1, 0, {0} },
        {0}
    }
},
/* 64 */ { .name = "audio balance", .count = 1, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "output", 0, 2, (const char *const[]){ "mono", "stereo" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, { 0x1ULL } },
        { "audio in1 L", 0, 1, 1, 0, { 0x2ULL } },
        { "audio in1 R", 4, 1, 1, 0, { 0x2ULL } },
        { "audio in2", 1, 1, 1, 0, { 0x1ULL } },
        { "audio in2 L", 1, 1, 1, 0, { 0x2ULL } },
        { "audio in2 R", 5, 1, 1, 0, { 0x2ULL } },
        { "mix", 2, 1, 0, 32768, {0} },
        { "audio out", 3, 0, 1, 0, { 0x1ULL } },
        { "audio outL", 3, 0, 1, 0, { 0x2ULL } },
        { "audio outR", 6, 0, 1, 0, { 0x2ULL } },
        {0}
    }
},
/* 65 */ { .name = "inverter", .count = 0, .group = ZOIBPATCH_ROUTING,
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "audio out", 1, 0, 1, 0, {0} },
        {0}
    }
},
/* 66 */ { .name = "fuzz", .count = 1, .group = ZOIBPATCH_NONLINEAR,
    .options = {
        { "model", 0, 4, (const char *const[]){ "efuzzy", "burly", "scoopy", "ugly" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "input gain", 1, 1, 0, 32767, {0}, Curve::FuzzIn },
        { "output gain", 2, 1, 0, 49149, {0}, Curve::DriveOut },
        { "audio out", 3, 0, 1, 0, {0} },
        {0}
    }
},
/* 67 */ { .name = "ghostverb", .count = 1, .group = ZOIBPATCH_REVERB,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0x3ULL } },
        { "audio in1", 0, 1, 1, 0, { 0x4ULL } },
        { "audio in2", 1, 1, 1, 0, { 0x4ULL } },
        { "decay/feedback", 2, 1, 0, 32767, {0} },
        { "modulation", 3, 1, 0, 32767, {0} },
        { "resonance", 4, 1, 0, 32767, {0} },
        { "mix", 5, 1, 0, 32767, {0} },
        { "audio out", 6, 0, 1, 0, { 0x1ULL } },
        { "audio out1", 6, 0, 1, 0, { 0x6ULL } },
        { "audio out2", 7, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 68 */ { .name = "cabinet sim", .count = 2, .group = ZOIBPATCH_FILTER,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "2in->2out", "1in->2out" } },
        { "type", 0, 7, (const char *const[]){ "4x12 full", "2x12 dark", "2x12 modern", "1x12", "1x8 lofi", "1x12 vint", "4x12 hifi" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, {0} },
        { "audio in2", 1, 1, 1, 0, { 0x2ULL } },
        { "audio out1", 2, 0, 1, 0, {0} },
        { "audio out2", 3, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 69 */ { .name = "flanger", .count = 3, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "control", 0, 3, (const char *const[]){ "rate", "tap tempo", "cv direct" } },
        { "type", 0, 3, (const char *const[]){ "1960s", "1970s", "thru-0" } },
    },
    .ports = (const struct port_spec[]){
        { "audio inL", 0, 1, 1, 0, {0} },
        { "audio inR", 1, 1, 1, 0, { 0x4ULL } },
        { "rate", 2, 1, 0, 6554, { 0, 0x1ULL }, Curve::Lfo },
        { "tap tempo in", 3, 1, 0, 0, { 0, 0x2ULL } },
        { "direct", 4, 1, 0, 0, { 0, 0x4ULL } },
        { "regeneration", 5, 1, 0, 39321, {0}, Curve::Level },
        { "width", 6, 1, 0, 32768, {0} },
        { "tone tilt eq", 7, 1, 0, 32768, {0}, Curve::Tilt },
        { "mix", 8, 1, 0, 32768, {0} },
        { "audio outL", 9, 0, 1, 0, {0} },
        { "audio outR", 10, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 70 */ { .name = "chorus", .count = 3, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "control", 0, 3, (const char *const[]){ "rate", "tap tempo", "cv direct" } },
        { "type", 0, 1, (const char *const[]){ "classic" } },
    },
    .ports = (const struct port_spec[]){
        { "audio inL", 0, 1, 1, 0, {0} },
        { "audio inR", 1, 1, 1, 0, { 0x4ULL } },
        { "rate", 2, 1, 0, 6554, { 0, 0x1ULL } },
        { "tap tempo in", 3, 1, 0, 0, { 0, 0x2ULL } },
        { "direct", 4, 1, 0, 0, { 0, 0x4ULL } },
        { "width", 5, 1, 0, 32768, {0} },
        { "tone tilt eq", 6, 1, 0, 32768, {0} },
        { "mix", 7, 1, 0, 32768, {0} },
        { "audio outL", 8, 0, 1, 0, {0} },
        { "audio outR", 9, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 71 */ { .name = "vibrato", .count = 3, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "control", 0, 3, (const char *const[]){ "rate", "tap tempo", "cv direct" } },
        { "waveform", 0, 4, (const char *const[]){ "sine", "triangle", "swung sine", "swung sine2" } },
    },
    .ports = (const struct port_spec[]){
        { "audio inL", 0, 1, 1, 0, {0} },
        { "audio inR", 1, 1, 1, 0, { 0x4ULL } },
        { "rate", 2, 1, 0, 32768, { 0, 0x1ULL } },
        { "tap tempo in", 3, 1, 0, 0, { 0, 0x2ULL } },
        { "direct", 4, 1, 0, 0, { 0, 0x4ULL } },
        { "width", 5, 1, 0, 32768, {0} },
        { "audio outL", 6, 0, 1, 0, {0} },
        { "audio outR", 7, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 72 */ { .name = "env filter", .count = 3, .group = ZOIBPATCH_FILTER,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "filter_type", 0, 3, (const char *const[]){ "bpf", "hpf", "lpf" } },
        { "direction", 0, 2, (const char *const[]){ "up", "down" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, {0} },
        { "audio in2", 1, 1, 1, 0, { 0x4ULL } },
        { "sensitivity", 2, 1, 0, 32768, {0} },
        { "min freq", 3, 1, 0, 13107, {0} },
        { "max freq", 4, 1, 0, 49152, {0} },
        { "filter Q", 5, 1, 0, 21626, {0} },
        { "audio out1", 6, 0, 1, 0, {0} },
        { "audio out2", 7, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 73 */ { .name = "ring Modulator", .count = 4, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "waveform", 0, 4, (const char *const[]){ "sine", "square", "triangle", "sawtooth" } },
        { "ext audio in", 0, 2, (const char *const[]){ "off", "on" } },
        { "duty cycle", 0, 2, (const char *const[]){ "off", "on" } },
        { "upsampling", 0, 2, (const char *const[]){ "none", "2X" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "frequency", 1, 1, 0, 0, { 0, 0x1ULL } },
        { "ext audio input", 2, 1, 1, 0, { 0, 0x2ULL } },
        { "duty cycle", 3, 1, 0, 32768, { 0, 0, 0x2ULL } },
        { "mix", 4, 1, 0, 32768, {0} },
        { "audio out", 5, 0, 1, 0, {0} },
        {0}
    }
},
/* 74 */ { .name = "hall reverb", .count = 0, .group = ZOIBPATCH_REVERB,
    .ports = (const struct port_spec[]){
        { "audio inL", 0, 1, 1, 0, {0} },
        { "audio inR", 1, 1, 1, 0, {0} },
        { "decay time", 2, 1, 0, 32767, {0}, Curve::HallDecay },
        { "low eq", 6, 1, 0, 32767, {0}, Curve::Tilt },
        { "hi (lpf freq)", 7, 1, 0, 32767, {0}, Curve::HallLpf },
        { "mix", 3, 1, 0, 32768, {0} },
        { "audio outL", 4, 0, 1, 0, {0} },
        { "audio outR", 5, 0, 1, 0, {0} },
        {0}
    }
},
/* 75 */ { .name = "pingpong delay", .count = 4, .group = ZOIBPATCH_DELAY,
    .options = {
        { "channels", 0, 2, (const char *const[]){ "1in->2out", "2in->2out" } },
        { "control", 0, 2, (const char *const[]){ "rate", "tap tempo" } },
        { "type", 0, 4, (const char *const[]){ "clean", "tape", "old tape", "bbd" } },
        { "tap ratio", 0, 10, (const char *const[]){ "1:1", "2:3", "1:2", "1:3", "3:8", "1:4", "3:16", "1:8", "1:16", "1:32" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0x1ULL } },
        { "audio in1", 0, 1, 1, 0, { 0x2ULL } },
        { "audio in2", 1, 1, 1, 0, { 0x2ULL } },
        { "delay time", 4, 1, 0, 32768, { 0, 0x1ULL }, Curve::Echo },
        { "tap tempo in", 5, 1, 0, 0, { 0, 0x2ULL } },
        { "feedback", 3, 1, 0, 22937, {0}, Curve::Level },
        { "mod rate", 6, 1, 0, 16384, {0}, Curve::Lfo },
        { "mod depth", 7, 1, 0, 13107, {0} },
        { "mix", 2, 1, 0, 13107, {0} },
        { "audio out1", 8, 0, 1, 0, {0} },
        { "audio out2", 9, 0, 1, 0, {0} },
        {0}
    }
},
/* 76 */ { .name = "audio mixer", .count = 3, .group = ZOIBPATCH_ROUTING,
    .options = {
        { "num channels", 0, 7, (const char *const[]){ "2", "3", "4", "5", "6", "7", "8" } },
        { "inputs", 0, 2, (const char *const[]){ "mono", "stereo" } },
        { "panning", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in1", 0, 1, 1, 0, { 0, 0x1ULL } },
        { "audio in1 L", 0, 1, 1, 0, { 0, 0x2ULL } },
        { "audio in1 R", 1, 1, 1, 0, { 0, 0x2ULL } },
        { "audio in2", 2, 1, 1, 0, { 0, 0x1ULL } },
        { "audio in2 L", 2, 1, 1, 0, { 0, 0x2ULL } },
        { "audio in2 R", 3, 1, 1, 0, { 0, 0x2ULL } },
        { "audio in3", 4, 1, 1, 0, { 0x7eULL, 0x1ULL } },
        { "audio in3 L", 4, 1, 1, 0, { 0x7eULL, 0x2ULL } },
        { "audio in3 R", 5, 1, 1, 0, { 0x7eULL, 0x2ULL } },
        { "audio in4", 6, 1, 1, 0, { 0x7cULL, 0x1ULL } },
        { "audio in4 L", 6, 1, 1, 0, { 0x7cULL, 0x2ULL } },
        { "audio in4 R", 7, 1, 1, 0, { 0x7cULL, 0x2ULL } },
        { "audio in5", 8, 1, 1, 0, { 0x78ULL, 0x1ULL } },
        { "audio in5 L", 8, 1, 1, 0, { 0x78ULL, 0x2ULL } },
        { "audio in5 R", 9, 1, 1, 0, { 0x78ULL, 0x2ULL } },
        { "audio in6", 10, 1, 1, 0, { 0x70ULL, 0x1ULL } },
        { "audio in6 L", 10, 1, 1, 0, { 0x70ULL, 0x2ULL } },
        { "audio in6 R", 11, 1, 1, 0, { 0x70ULL, 0x2ULL } },
        { "audio in7", 12, 1, 1, 0, { 0x60ULL, 0x1ULL } },
        { "audio in7 L", 12, 1, 1, 0, { 0x60ULL, 0x2ULL } },
        { "audio in7 R", 13, 1, 1, 0, { 0x60ULL, 0x2ULL } },
        { "audio in8", 14, 1, 1, 0, { 0x40ULL, 0x1ULL } },
        { "audio in8 L", 14, 1, 1, 0, { 0x40ULL, 0x2ULL } },
        { "audio in8 R", 15, 1, 1, 0, { 0x40ULL, 0x2ULL } },
        { "gain 1", 16, 1, 0, 54615, {0} },
        { "gain 2", 17, 1, 0, 54615, {0} },
        { "gain 3", 18, 1, 0, 54615, { 0x7eULL } },
        { "gain 4", 19, 1, 0, 54615, { 0x7cULL } },
        { "gain 5", 20, 1, 0, 54615, { 0x78ULL } },
        { "gain 6", 21, 1, 0, 54615, { 0x70ULL } },
        { "gain 7", 22, 1, 0, 54615, { 0x60ULL } },
        { "gain 8", 23, 1, 0, 54615, { 0x40ULL } },
        { "pan 1", 24, 1, 0, 32768, { 0, 0, 0x2ULL } },
        { "pan 2", 25, 1, 0, 32768, { 0, 0, 0x2ULL } },
        { "pan 3", 26, 1, 0, 32768, { 0x7eULL, 0, 0x2ULL } },
        { "pan 4", 27, 1, 0, 32768, { 0x7cULL, 0, 0x2ULL } },
        { "pan 5", 28, 1, 0, 32768, { 0x78ULL, 0, 0x2ULL } },
        { "pan 6", 29, 1, 0, 32768, { 0x70ULL, 0, 0x2ULL } },
        { "pan 7", 30, 1, 0, 32768, { 0x60ULL, 0, 0x2ULL } },
        { "pan 8", 31, 1, 0, 32768, { 0x40ULL, 0, 0x2ULL } },
        { "audio out", 32, 0, 1, 0, { 0, 0x1ULL, 0x1ULL } },
        { "audio outL", 32, 0, 1, 0, { 0, 0x1ULL, 0x2ULL } },
        { "audio outL", 32, 0, 1, 0, { 0, 0x2ULL } },
        { "audio outR", 33, 0, 1, 0, { 0, 0x1ULL, 0x2ULL } },
        { "audio outR", 33, 0, 1, 0, { 0, 0x2ULL } },
        {0}
    }
},
/* 77 */ { .name = "cv flip flop", .count = 0, .group = ZOIBPATCH_CONTROL,
    .ports = (const struct port_spec[]){
        { "cv input", 0, 1, 0, 0, {0} },
        { "cv output", 1, 0, 0, 0, {0} },
        {0}
    }
},
/* 78 */ { .name = "diffuser", .count = 0, .group = ZOIBPATCH_REVERB,
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "gain", 1, 1, 0, 0, {0} },
        { "size", 2, 1, 0, 32768, {0} },
        { "mod width", 3, 1, 0, 0, {0} },
        { "mod rate", 4, 1, 0, 0, {0} },
        { "audio out", 5, 0, 1, 0, {0} },
        {0}
    }
},
/* 79 */ { .name = "reverb lite", .count = 1, .group = ZOIBPATCH_REVERB,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0x3ULL } },
        { "audio inL", 0, 1, 1, 0, { 0x4ULL } },
        { "audio inR", 1, 1, 1, 0, { 0x4ULL } },
        { "decay time", 2, 1, 0, 32767, {0} },
        { "mix", 3, 1, 0, 32768, {0} },
        { "audio out", 4, 0, 1, 0, { 0x1ULL } },
        { "audio outL", 4, 0, 1, 0, { 0x6ULL } },
        { "audio outR", 5, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 80 */ { .name = "room reverb", .count = 0, .group = ZOIBPATCH_REVERB,
    .ports = (const struct port_spec[]){
        { "audio inL", 0, 1, 1, 0, {0} },
        { "audio inR", 1, 1, 1, 0, {0} },
        { "decay time", 2, 1, 0, 10922, {0} },
        { "low eq", 3, 1, 0, 32767, {0} },
        { "high (lpf freq)", 4, 1, 0, 32767, {0} },
        { "mix", 5, 1, 0, 32768, {0} },
        { "audio outL", 6, 0, 1, 0, {0} },
        { "audio outR", 7, 0, 1, 0, {0} },
        {0}
    }
},
/* 81 */ { .name = "pixel", .count = 1, .group = ZOIBPATCH_DISPLAY,
    .options = {
        { "control", 0, 2, (const char *const[]){ "cv", "audio" } },
    },
    .ports = (const struct port_spec[]){
        { "cv in", 0, 1, 0, 0, { 0x1ULL } },
        { "audio in", 1, 1, 1, 0, { 0x2ULL } },
        {0}
    }
},
/* 82 */ { .name = "midi clock in", .count = 4, .group = ZOIBPATCH_CLOCK,
    .options = {
        { "clock out", 0, 2, (const char *const[]){ "disabled", "enabled" } },
        { "reset out", 0, 2, (const char *const[]){ "disabled", "enabled" } },
        { "run out", 0, 2, (const char *const[]){ "disabled", "enabled" } },
        { "beat modifier", 0, 11, (const char *const[]){ "1", "2", "3", "4", "6", "12", "1/12", "1/6", "1/4", "1/3", "1/2" } },
    },
    .ports = (const struct port_spec[]){
        { "quarter out", 0, 0, 0, 0, {0} },
        { "clock out", 1, 0, 0, 0, { 0x2ULL } },
        { "reset out", 2, 0, 0, 0, { 0, 0x2ULL } },
        { "running output", 3, 0, 0, 0, { 0, 0, 0x2ULL } },
        {0}
    }
},
/* 83 */ { .name = "granular", .count = 5, .group = ZOIBPATCH_DELAY,
    .options = {
        { "num grains", 0, 8, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8" } },
        { "channels", 0, 2, (const char *const[]){ "mono", "stereo" } },
        { "pos control", 0, 2, (const char *const[]){ "cv", "tap" } },
        { "size control", 0, 2, (const char *const[]){ "cv", "tap" } },
        { "max grain size", 0, 3, (const char *const[]){ "1s", "4s", "16s" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0, 0x1ULL } },
        { "audio inL", 0, 1, 1, 0, { 0, 0x2ULL } },
        { "audio inR", 1, 1, 1, 0, { 0, 0x2ULL } },
        { "grain length", 2, 1, 0, 32767, {0} },
        { "grain position", 3, 1, 0, 4095, {0} },
        { "density", 4, 1, 0, 65535, {0} },
        { "texture", 5, 1, 0, 32767, {0} },
        { "speed/pitch", 6, 1, 0, 32767, {0} },
        { "freeze", 7, 1, 0, 0, {0} },
        { "audio out", 8, 0, 1, 0, { 0, 0x1ULL } },
        { "audio outL", 8, 0, 1, 0, { 0, 0x2ULL } },
        { "audio outR", 9, 0, 1, 0, { 0, 0x2ULL } },
        {0}
    }
},
/* 84 */ { .name = "midi clock out", .count = 4, .group = ZOIBPATCH_CLOCK,
    .options = {
        { "input", 0, 2, (const char *const[]){ "tap", "cv control" } },
        { "run in", 0, 2, (const char *const[]){ "enabled", "disabled" } },
        { "reset in", 0, 2, (const char *const[]){ "enabled", "disabled" } },
        { "position", 0, 2, (const char *const[]){ "disabled", "enabled" } },
    },
    .ports = (const struct port_spec[]){
        { "tap control", 0, 1, 0, 0, { 0x1ULL } },
        { "cv control", 0, 1, 0, 3277, { 0x2ULL } },
        { "sent:", 1, 1, 0, 0, { 0, 0x1ULL } },
        { "reset", 2, 1, 0, 0, { 0, 0, 0x1ULL } },
        { "send position", 3, 1, 0, 0, { 0, 0, 0, 0x2ULL } },
        { "song position", 4, 1, 0, 0, { 0, 0, 0, 0x2ULL } },
        {0}
    }
},
/* 85 */ { .name = "tap to cv", .count = 2, .group = ZOIBPATCH_CLOCK,
    .options = {
        { "range control", 0, 2, (const char *const[]){ "off", "on" } },
        { "time scale", 0, 2, (const char *const[]){ "linear", "exponent" } },
    },
    .ports = (const struct port_spec[]){
        { "tap input", 0, 1, 0, 0, {0} },
        { "min time", 1, 1, 0, 0, { 0x2ULL } },
        { "max time", 2, 1, 0, 65535, { 0x2ULL } },
        { "output", 3, 0, 0, 0, {0} },
        {0}
    }
},
/* 86 */ { .name = "midi pitch bend in", .count = 1, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "pitch bend", 0, 0, 0, 0, {0} },
        {0}
    }
},
{}, /* 87 */
{}, /* 88 */
{}, /* 89 */
{}, /* 90 */
{}, /* 91 */
{}, /* 92 */
{}, /* 93 */
{}, /* 94 */
{}, /* 95 */
{}, /* 96 */
{}, /* 97 */
{}, /* 98 */
{}, /* 99 */
{}, /* 100 */
{}, /* 101 */
{}, /* 102 */
/* 103 */ { .name = "device control", .count = 1, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "control", 0, 3, (const char *const[]){ "bypass", "stomp aux", "perform" } },
    },
    .ports = (const struct port_spec[]){
        { "value", 0, 1, 0, 0, {0} },
        {0}
    }
},
/* 104 */ { .name = "cv mixer", .count = 2, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "num channels", 0, 8, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8" } },
        { "mode", 0, 2, (const char *const[]){ "summing", "average" } },
    },
    .ports = (const struct port_spec[]){
        { "cv in 1", 0, 1, 0, 0, {0} },
        { "cv in 2", 1, 1, 0, 0, { 0xfeULL } },
        { "cv in 3", 2, 1, 0, 0, { 0xfcULL } },
        { "cv in 4", 3, 1, 0, 0, { 0xf8ULL } },
        { "cv in 5", 4, 1, 0, 0, { 0xf0ULL } },
        { "cv in 6", 5, 1, 0, 0, { 0xe0ULL } },
        { "cv in 7", 6, 1, 0, 0, { 0xc0ULL } },
        { "cv in 8", 7, 1, 0, 0, { 0x80ULL } },
        { "atten 1", 8, 1, 0, 32768, {0} },
        { "atten 2", 9, 1, 0, 32768, { 0xfeULL } },
        { "atten 3", 10, 1, 0, 32768, { 0xfcULL } },
        { "atten 4", 11, 1, 0, 32768, { 0xf8ULL } },
        { "atten 5", 12, 1, 0, 32768, { 0xf0ULL } },
        { "atten 6", 13, 1, 0, 32768, { 0xe0ULL } },
        { "atten 7", 14, 1, 0, 32768, { 0xc0ULL } },
        { "atten 8", 15, 1, 0, 32768, { 0x80ULL } },
        { "cv output", 16, 0, 0, 0, {0} },
        {0}
    }
},
/* 105 */ { .name = "logic gate", .count = 3, .group = ZOIBPATCH_CONTROL,
    .options = {
        { "operation", 0, 7, (const char *const[]){ "AND", "OR", "NOR", "NAND", "XOR", "XNOR", "NOT" } },
        { "num of inputs", 0, 37, (const char *const[]){ "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38" } },
        { "threshold", 0, 2, (const char *const[]){ "off", "on" } },
    },
    .ports = (const struct port_spec[]){
        { "logic input", 0, 1, 0, 0, {0} },
        { "logic input", 1, 1, 0, 0, { 0x3fULL } },
        { "logic input", 2, 1, 0, 0, { 0x3fULL, 0x1ffffffffeULL } },
        { "logic input", 3, 1, 0, 0, { 0x3fULL, 0x1ffffffffcULL } },
        { "logic input", 4, 1, 0, 0, { 0x3fULL, 0x1ffffffff8ULL } },
        { "logic input", 5, 1, 0, 0, { 0x3fULL, 0x1ffffffff0ULL } },
        { "logic input", 6, 1, 0, 0, { 0x3fULL, 0x1fffffffe0ULL } },
        { "logic input", 7, 1, 0, 0, { 0x3fULL, 0x1fffffffc0ULL } },
        { "logic input", 8, 1, 0, 0, { 0x3fULL, 0x1fffffff80ULL } },
        { "logic input", 9, 1, 0, 0, { 0x3fULL, 0x1fffffff00ULL } },
        { "logic input", 10, 1, 0, 0, { 0x3fULL, 0x1ffffffe00ULL } },
        { "logic input", 11, 1, 0, 0, { 0x3fULL, 0x1ffffffc00ULL } },
        { "logic input", 12, 1, 0, 0, { 0x3fULL, 0x1ffffff800ULL } },
        { "logic input", 13, 1, 0, 0, { 0x3fULL, 0x1ffffff000ULL } },
        { "logic input", 14, 1, 0, 0, { 0x3fULL, 0x1fffffe000ULL } },
        { "logic input", 15, 1, 0, 0, { 0x3fULL, 0x1fffffc000ULL } },
        { "logic input", 16, 1, 0, 0, { 0x3fULL, 0x1fffff8000ULL } },
        { "logic input", 17, 1, 0, 0, { 0x3fULL, 0x1fffff0000ULL } },
        { "logic input", 18, 1, 0, 0, { 0x3fULL, 0x1ffffe0000ULL } },
        { "logic input", 19, 1, 0, 0, { 0x3fULL, 0x1ffffc0000ULL } },
        { "logic input", 20, 1, 0, 0, { 0x3fULL, 0x1ffff80000ULL } },
        { "logic input", 21, 1, 0, 0, { 0x3fULL, 0x1ffff00000ULL } },
        { "logic input", 22, 1, 0, 0, { 0x3fULL, 0x1fffe00000ULL } },
        { "logic input", 23, 1, 0, 0, { 0x3fULL, 0x1fffc00000ULL } },
        { "logic input", 24, 1, 0, 0, { 0x3fULL, 0x1fff800000ULL } },
        { "logic input", 25, 1, 0, 0, { 0x3fULL, 0x1fff000000ULL } },
        { "logic input", 26, 1, 0, 0, { 0x3fULL, 0x1ffe000000ULL } },
        { "logic input", 27, 1, 0, 0, { 0x3fULL, 0x1ffc000000ULL } },
        { "logic input", 28, 1, 0, 0, { 0x3fULL, 0x1ff8000000ULL } },
        { "logic input", 29, 1, 0, 0, { 0x3fULL, 0x1ff0000000ULL } },
        { "logic input", 30, 1, 0, 0, { 0x3fULL, 0x1fe0000000ULL } },
        { "logic input", 31, 1, 0, 0, { 0x3fULL, 0x1fc0000000ULL } },
        { "logic input", 32, 1, 0, 0, { 0x3fULL, 0x1f80000000ULL } },
        { "logic input", 33, 1, 0, 0, { 0x3fULL, 0x1f00000000ULL } },
        { "logic input", 34, 1, 0, 0, { 0x3fULL, 0x1e00000000ULL } },
        { "logic input", 35, 1, 0, 0, { 0x3fULL, 0x1c00000000ULL } },
        { "logic input", 36, 1, 0, 0, { 0x3fULL, 0x1800000000ULL } },
        { "logic input", 37, 1, 0, 0, { 0x3fULL, 0x1000000000ULL } },
        { "threshold", 38, 1, 0, 0, { 0, 0, 0x2ULL } },
        { "logic cv out", 39, 0, 0, 0, {0} },
        {0}
    }
},
/* 106 */ { .name = "reverse delay", .count = 2, .group = ZOIBPATCH_DELAY,
    .options = {
        { "channels", 0, 2, (const char *const[]){ "mono", "stereo" } },
        { "control", 0, 2, (const char *const[]){ "rate", "tap tempo" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, { 0x1ULL } },
        { "audio inL", 0, 1, 1, 0, { 0x2ULL } },
        { "audio inR", 1, 1, 1, 0, { 0x2ULL } },
        { "delay time", 2, 1, 0, 32768, { 0, 0x1ULL } },
        { "tap tempo in", 3, 1, 0, 0, { 0, 0x2ULL } },
        { "tap ratio", 4, 1, 0, 0, { 0, 0x2ULL } },
        { "feedback", 5, 1, 0, 22937, {0} },
        { "pitch", 6, 1, 0, 32768, {0} },
        { "mix", 7, 1, 0, 13107, {0} },
        { "audio out", 8, 0, 1, 0, { 0x1ULL } },
        { "audio outL", 8, 0, 1, 0, { 0x2ULL } },
        { "audio outR", 9, 0, 1, 0, { 0x2ULL } },
        {0}
    }
},
/* 107 */ { .name = "univibe", .count = 2, .group = ZOIBPATCH_MODULATION,
    .options = {
        { "channels", 0, 3, (const char *const[]){ "1in->1out", "1in->2out", "2in->2out" } },
        { "control", 0, 3, (const char *const[]){ "rate", "tap tempo", "cv direct" } },
    },
    .ports = (const struct port_spec[]){
        { "audio in", 0, 1, 1, 0, {0} },
        { "audio inR", 1, 1, 1, 0, { 0x4ULL } },
        { "rate", 2, 1, 0, 32768, { 0, 0x1ULL } },
        { "tap tempo in", 3, 1, 0, 0, { 0, 0x2ULL } },
        { "direct control", 4, 1, 0, 0, { 0, 0x4ULL } },
        { "depth", 5, 1, 0, 32768, {0} },
        { "resonance", 6, 1, 0, 21790, {0} },
        { "mix", 7, 1, 0, 32768, {0} },
        { "audio out", 8, 0, 1, 0, {0} },
        { "audio outR", 9, 0, 1, 0, { 0x6ULL } },
        {0}
    }
},
/* 108 */ { .name = "midi pitch bend out", .count = 1, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "pitch bend", 0, 1, 0, 0, {0} },
        {0}
    }
},
/* 109 */ { .name = "midi pressure out", .count = 1, .group = ZOIBPATCH_MIDI_IO,
    .options = {
        { "midi channel", 0, 16, (const char *const[]){ "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" } },
    },
    .ports = (const struct port_spec[]){
        { "pressure out", 0, 1, 0, 0, {0} },
        {0}
    }
},
};
