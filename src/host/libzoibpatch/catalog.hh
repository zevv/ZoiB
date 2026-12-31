#pragma once
#include "zoibpatch.h"

namespace zoibpatch {
const zoibpatch_type *match(const zoib_type &);
zoibpatch_jack knob(const zoibpatch_layout &, const zoib_parameter &);
}
