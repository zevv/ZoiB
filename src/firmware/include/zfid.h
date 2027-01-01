/* zfid.h: the function ids (FIDs) of all sub-modules, in one place.
 *
 * A saved patch stores the FID in opt[7].
 * Never change a value.
 * Never reuse a retired value.
 * A new module takes the highest value in the enum plus one. Do not fill gaps.
 */
#ifndef ZFID_H
#define ZFID_H

#include "zint.h"

enum class Fid : uint32_t {
    /* 0: retired */
    /* 1: retired */
    Repitch = 2,
    Transport = 3,
    SyncLfo = 4,
    /* 6: retired */
    /* 7: retired */
    /* 8: retired */
    Conv = 9,
    /* 13: retired */
    Nam = 14,
    Iq = 15,
    SyncGate = 16,
    Buffer = 17,
    Head = 18,
};

#endif
