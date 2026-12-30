/*
 * Exact fixed-point arithmetic for modules. Header only, no runtime helpers.
 *
 * Audio and CV use the same signed Q1.31 format: a word x represents x / 2^31.
 * The range includes -1 but not +1. Saturation clips to the nearest rail.
 * Rounded products use round-to-nearest, ties-to-even (RNE); truncated
 * products round toward minus infinity.
 */

#ifndef ZFIX_H
#define ZFIX_H

#include "ztypes.h"

typedef int32_t zq31_t;     /* 31 fractional bits */
typedef int32_t zq16_t;     /* 16 fractional bits */

constexpr int ZF_Q16_ONE = 1 << 16;

static inline int32_t zf_ceil_q16(zq16_t x)
{
    return (x >> 16) + ((uint16_t)x != 0);
}

static inline int32_t zf_clamp(int32_t x, int32_t lo, int32_t hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}


/* Wide products */

/* Return the exact product as two words: a * b = hi * 2^32 + lo.
 * Only the high halves are signed. Four 16x16 products avoid __muldi3. */
static inline void zf_mul64(int32_t a, int32_t b, int32_t *hi, uint32_t *lo)
{
    int32_t ah = a >> 16;
    int32_t bh = b >> 16;
    uint32_t al = (uint32_t)a & 0xffff;
    uint32_t bl = (uint32_t)b & 0xffff;

    uint32_t lower = al * bl;
    int32_t upper = ah * bh;
    int32_t cross1 = ah * (int32_t)bl;
    int32_t cross2 = (int32_t)al * bh;

    /* Add each cross term at bit 16, carrying into the upper word. */
    uint32_t sum = lower + ((uint32_t)cross1 << 16);
    upper += (cross1 >> 16) + (sum < lower);
    lower = sum;

    sum = lower + ((uint32_t)cross2 << 16);
    upper += (cross2 >> 16) + (sum < lower);

    *hi = upper;
    *lo = sum;
}

/* Compare a*b with c*d. All operands must be nonnegative; only the sign
 * of the result is meaningful. */
static inline int zf_cmp_products(int32_t a, int32_t b, int32_t c, int32_t d)
{
#ifdef ZOIB_HOST
    int64_t x = (int64_t)a * b;
    int64_t y = (int64_t)c * d;

    return (x > y) - (x < y);
#else
    /* With sign bits clear, the fractional high partial cannot saturate.
     * The builtin gives exactly floor(product / 2^31). */
    int32_t x = __builtin_bfin_mult_fr1x32x32(a, b);
    int32_t y = __builtin_bfin_mult_fr1x32x32(c, d);

    if (x != y)
        return x - y;

    /* Bit 31 agrees too, so comparing the unsigned low words is exact. */
    uint32_t lx = (uint32_t)a * b;
    uint32_t ly = (uint32_t)c * d;

    return (lx > ly) - (lx < ly);
#endif
}

/* Shift a signed two-word product right by 1..31 bits, optionally round
 * to nearest even, then saturate to a signed word. */
static inline int32_t zf_shr64(int32_t hi, uint32_t lo, unsigned k, int round)
{
    uint32_t lower = (lo >> k) | ((uint32_t)hi << (32 - k));
    int32_t upper = hi >> k;

    if (round) {
        uint32_t remainder = lo & ((1u << k) - 1);
        uint32_t half = 1u << (k - 1);

        if (remainder > half || (remainder == half && (lower & 1))) {
            ++lower;
            upper += (lower == 0);
        }
    }

    /* A representable result has only sign extension in the upper word. */
    if (upper == 0 && !(lower >> 31))
        return (int32_t)lower;
    if (upper == -1 && (lower >> 31))
        return (int32_t)lower;

    return upper < 0 ? (int32_t)0x80000000 : 0x7fffffff;
}


/* Q31 multiplication and mixing */

/* Do not use __builtin_bfin_mult_fr1x32x32 for general signed products.
 * It saturates the 0x8000 * 0x8000 high partial early: squaring 0x80000001
 * yields 0x7ffffffd instead of the exact truncated 0x7ffffffe. */

/* RNE(a * b / 2^31). The only overflow is (-1) * (-1), clipped to +FS. */
static inline zq31_t zf_mul_rnd(zq31_t a, zq31_t b)
{
    int32_t hi;
    uint32_t lo;

    zf_mul64(a, b, &hi, &lo);
    return zf_shr64(hi, lo, 31, 1);
}

/* floor(a * b / 2^31), with the same saturation as zf_mul_rnd. */
static inline zq31_t zf_mul_trn(zq31_t a, zq31_t b)
{
    int32_t hi;
    uint32_t lo;

    zf_mul64(a, b, &hi, &lo);
    return zf_shr64(hi, lo, 31, 0);
}

/* Apply gain 2^s before rounding, 0 <= s <= 30. Round and saturate once. */
static inline zq31_t zf_mul_rnd_shl(zq31_t a, zq31_t b, unsigned s)
{
    int32_t hi;
    uint32_t lo;

    zf_mul64(a, b, &hi, &lo);
    return zf_shr64(hi, lo, 31 - s, 1);
}

/* Linear blend from a to b, 0 <= w <= 32768. Complementary weights bound
 * both partial sums. Truncate only after adding the two contributions. */
static inline zq31_t zf_blend_q15(zq31_t a, zq31_t b, int32_t w)
{
    int32_t wa = 32768 - w;

#ifdef ZOIB_HOST
    return (zq31_t)(((int64_t)a * wa + (int64_t)b * w) >> 15);
#else
    int32_t hi = (a >> 16) * wa + (b >> 16) * w;
    uint32_t lo = ((uint32_t)a & 65535) * (uint32_t)wa +
                  ((uint32_t)b & 65535) * (uint32_t)w;

    return hi * 2 + (int32_t)(lo >> 15);
#endif
}


/* Saturating word operations
 *
 * Negation and absolute value map INT32_MIN to INT32_MAX. A negative
 * left shift is an arithmetic right shift. Shift counts are in [-31, 31].
 */

#ifdef ZOIB_HOST

static inline int32_t zf_sat32(int64_t x)
{
    if (x > INT32_MAX)
        return INT32_MAX;
    if (x < INT32_MIN)
        return INT32_MIN;

    return (int32_t)x;
}

static inline int32_t zf_add(int32_t a, int32_t b)
{
    return zf_sat32((int64_t)a + b);
}

static inline int32_t zf_sub(int32_t a, int32_t b)
{
    return zf_sat32((int64_t)a - b);
}

static inline int32_t zf_neg(int32_t a)
{
    return a == INT32_MIN ? INT32_MAX : -a;
}

static inline int32_t zf_abs(int32_t a)
{
    return a < 0 ? zf_neg(a) : a;
}

static inline int32_t zf_shl(int32_t a, int s)
{
    if (s < 0)
        return a >> -s;

    return zf_sat32((int64_t)a * ((int64_t)1 << s));
}

#else   /* Blackfin */

static inline int32_t zf_add(int32_t a, int32_t b)
{
    return __builtin_bfin_add_fr1x32(a, b);
}

static inline int32_t zf_sub(int32_t a, int32_t b)
{
    return __builtin_bfin_sub_fr1x32(a, b);
}

static inline int32_t zf_neg(int32_t a)
{
    return __builtin_bfin_negate_fr1x32(a);
}

static inline int32_t zf_abs(int32_t a)
{
    return __builtin_bfin_abs_fr1x32(a);
}

static inline int32_t zf_shl(int32_t a, int s)
{
    return __builtin_bfin_shl_fr1x32(a, s);
}

#endif  /* ZOIB_HOST */
#endif  /* ZFIX_H */
