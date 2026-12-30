#include "zoia.h"
#include "zfix.h"
#include "zpackage.h"

ZOIB_QUALITY(Quality::Bad);

// 5.41 audio mixer. A single source still loses its low two bits. For
// fan-in, truncate each source separately and saturate in list order;
// stock applies the final saturating left shift after the last cable.
extern "C" unsigned unity_mix(const int32_t *src, unsigned first, const zlist_t *next, int32_t *dst)
{
    if (first && !next) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) dst[i] = src[i] & ~3;
        return (unsigned)fw_audio_next_destination;
    }
    if (first) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) dst[i] = src[i] >> 2;
    } else {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) dst[i] = zf_add(dst[i], src[i] >> 2);
    }
    return (unsigned)fw_audio_next_source;
}

// Mid-function bridge after stock ramp selection. Test the displaced load
// (current gain, Q29), not the requested gain. Only unity pays for a call.
// R1/R2 already hold first/next. Preserve R0 (ramp count) in R7 across it.
extern char unity_entry[];
__asm__(R"(
    .text
    .align 4
    .global _unity_entry
_unity_entry:
    R3 = [P0 + 12]; R7 = 0; BITSET(R7, 29);
    CC = R3 == R7; IF !CC JUMP .Lstock;
    R7 = R0; R0 = P1;
    [--SP] = P4; SP += -12;
    P2.L = _unity_mix; P2.H = _unity_mix; CALL (P2);
    SP += 16;
    P2 = R0; R0 = R7; R1 = 0; JUMP (P2);
.Lstock:
    P2.L = _fw_audio_gain_resume; P2.H = _fw_audio_gain_resume;
    CC = R1 == 0; JUMP (P2);
)");

ZHOOK_JUMP(fw_hook_audio_gain, unity_entry);
