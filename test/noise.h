/* Deterministic test noise shared by the DSP runners. */
#ifndef TEST_NOISE_H
#define TEST_NOISE_H
#include <stdint.h>

/* Uniform in [-1, 1), fixed seed. */
static uint64_t noise_seed = 1;
static inline double noise(void)
{
    noise_seed = noise_seed * 6364136223846793005u + 1442695040888963407u;
    return (int64_t)noise_seed / 0x1p63;
}

static inline void noise_reset(void) { noise_seed = 1; }

#endif
