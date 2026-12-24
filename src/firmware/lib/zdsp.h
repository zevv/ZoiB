/* Contiguous DSP windows. The caller owns history, padding and alignment.
 * Blackfin hardware loops require a positive count; handle empty windows
 * before entering them. As in the calling ABI, L0..3 must be zero. */
#ifndef ZDSP_H
#define ZDSP_H

#include "zfix.h"

/* Use only when a loop must specialize on constant arguments. Otherwise
 * the compiler may share a generic loop and lose hardware loop setup. */
#ifdef ZOIB_HOST
#define ZDSP_INLINE inline
#else
#define ZDSP_INLINE inline __attribute__((always_inline))
#endif

/* After shifting, samples fit int16_t. Differences need 17 bits.
 * The caller bounds n so the sum fits int32_t. */
static inline int32_t zdsp_l1(const int32_t *p, int n, int shift)
{
    int32_t sum = 0;

    for (; n; --n)
        sum += zf_abs(*p++ >> shift);

    return sum;
}

static inline int32_t zdsp_sad(const int32_t *a, const int32_t *b, int n, int shift)
{
    int32_t err = 0;

#ifndef ZOIB_HOST
    if (!shift && n) {
        /* Pipeline one difference behind the loads. The initial zero and
         * final drain avoid reading past either window. Use a P and an I
         * register for the two load slots. */
        int32_t d = 0;
        int32_t x, y;

        __asm__(
            "   LSETUP (1f, 2f) LC1 = %[n];\n\t"
            "1: %[d] = ABS %[d] || %[x] = [%[a]++] || %[y] = [%[b]++];\n\t"
            "   %[sum] = %[sum] + %[d];\n\t"
            "2: %[d] = %[x] - %[y];"

            : [sum] "+d"(err), [d] "+d"(d),
              [x] "=&d"(x), [y] "=&d"(y),
              [a] "+a"(a), [b] "+b"(b)
            : [n] "a"(n)
            : "LC1", "LT1", "LB1", "memory"
        );

        return err + zf_abs(d);
    }
#endif
    for (; n; --n)
        err += zf_abs((*a++ >> shift) - (*b++ >> shift));

    return err;
}

/* Q14 row, L1 norm < 2 so every Q30 partial sum fits. Round
 * Q31 audio to Q16 (ties toward +infinity) before the MAC, then saturate. */
static inline zq31_t zdsp_fir_q14(const zq31_t *p, const int16_t *c, unsigned n)
{
#ifdef ZOIB_HOST
    int32_t sum = 0;

    for (unsigned i = 0; i < n; ++i) {
        zq16_t sample = ((p[i] >> 14) + 1) >> 1;
        sum += sample * c[i];
    }
#else
    /* Rounded samples span [-65536,65536]. Use both MACs for one tap:
     * A0 gets signed high halves, A1 unsigned low halves times signed
     * coefficients. Load the next tap in parallel, starting with x=0. */
    int32_t x = 0;
    int32_t k = 0;

    if (!n)
        return 0;

    __asm__(
        "   A1 = A0 = 0;\n\t"
        "   LSETUP (1f, 2f) LC1 = %[n];\n\t"
        "1: A1 += %[k].L * %[x].L (M), A0 += %[k].L * %[x].H (IS)"
        "   || %[k] = W [%[c]++] (X) || %[x] = [%[p]++];\n\t"
        "   %[x] >>>= 14;\n\t"
        "   %[x] += 1;\n\t"
        "2: %[x] >>>= 1;\n\t"

        "   A1 += %[k].L * %[x].L (M), A0 += %[k].L * %[x].H (IS);\n\t"
        "   %[x] = A0.W;\n\t"
        "   %[k] = A1.W;"

        : [x] "+d"(x), [k] "+d"(k),
          [p] "+b"(p), [c] "+a"(c)
        : [n] "a"(n)
        : "A0", "A1", "LC1", "LT1", "LB1", "memory"
    );

    /* Combine the high and low contributions modulo 2^32. */
    int32_t sum = (int32_t)(((uint32_t)x << 16) + (uint32_t)k);
#endif
    return zf_shl(sum, 1);
}

/* Same row contract; saturate each bank separately before blending. */
static inline zq31_t zdsp_fir_blend_q14(const zq31_t *p,
                                         const int16_t *ca, const int16_t *cb,
                                         unsigned n, int32_t w)
{
#ifdef ZOIB_HOST
    zq31_t a = zdsp_fir_q14(p, ca, n);
    zq31_t b = zdsp_fir_q14(p, cb, n);
#else
    /* Two rows share the audio load and rounding. Accumulate the previous
     * products while loading the next tap, then drain the last pair. */
    int32_t a = 0, b = 0;
    int32_t x = 0, y = 0;
    int32_t k;

    if (!n)
        return 0;

    __asm__(
        "   LSETUP (1f, 2f) LC1 = %[n];\n\t"
        "1: %[a] = %[a] + %[x] (NS) || %[k] = W [%[ca]++] (X) || %[x] = [%[p]++];\n\t"
        "   %[b] = %[b] + %[y] (NS) || %[y] = W [%[cb]++] (X);\n\t"
        "   %[x] >>>= 14;\n\t"
        "   %[x] += 1;\n\t"
        "   %[x] >>>= 1;\n\t"
        "   %[y] *= %[x];\n\t"
        "2: %[x] *= %[k];"

        : [a] "+d"(a), [b] "+d"(b),
          [x] "+d"(x), [y] "+d"(y), [k] "=&d"(k),
          [p] "+b"(p), [ca] "+a"(ca), [cb] "+a"(cb)
        : [n] "a"(n)
        : "LC1", "LT1", "LB1", "memory"
    );

    a = zf_shl(a + x, 1);
    b = zf_shl(b + y, 1);
#endif
    return zf_blend_q15(a, b, w);
}

#endif
