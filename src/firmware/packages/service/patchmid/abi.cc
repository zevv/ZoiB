#include "abi.h"

ZOIB_QUALITY(ZOIB_BAD);
struct patchmid_bindings zpm_imports ZOIB_IMPORTS;

zoib_result zoib_init(const void *previous)
{
    if (previous) return ZOIB_ENOTSUP;
    return zpm_imports.midi->subscribe(ZPM_SERVICE, patchmid_command);
}
