/* Native declarations used by the inline module IO helpers. */
#ifndef ZHOST_MOD_H
#define ZHOST_MOD_H

#include "ztypes.h"

void *fw_alloc(int kind, unsigned size);
int32_t zhost_sine_sample(uint16_t index);

#endif
