#pragma once
#include "zint.h"

// 5.41 stock sequencer: the SAVE codec at 0x5f840 narrows steps to a byte.
constexpr bool patch_options_fit(unsigned code, const uint8_t *options)
{
    return code != 4 || (options[0] + 1) * (options[1] + 1) <= 255;
}
