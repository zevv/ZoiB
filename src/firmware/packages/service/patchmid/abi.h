#pragma once
#include "zmon.h"
#include "zpackage.h"
#include "zpatch.h"
#include "wire/patchmid.h"

struct patchmid_bindings {
    const struct zoib_MIDI_v2 *midi;
    const struct zoib_PATCH_v9 *graph;
};
extern struct patchmid_bindings zpm_imports;
extern "C" zoib_result patchmid_command(uint8_t *, unsigned, unsigned *);
