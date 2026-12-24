/* Selected-jack text shared by the Transport family. The 5.41 formatter
 * buffer is 16 bytes, including NUL. No direct writes to the panel. */
#ifndef ZTIME_PANEL_H
#define ZTIME_PANEL_H
#include "ztime.h"

static inline char *ztime_label(char *buf, unsigned id)
{
    *buf++ = 'A' + id;
    *buf++ = ' ';
    return buf;
}

static inline void ztime_text(char *buf, const char *text)
{
    while ((*buf++ = *text++) != '\0')
        ;
}

static inline void ztime_bpm(char *buf, unsigned bpm)
{
    unsigned h = bpm * 41u >> 12; /* exact floor(bpm / 100) on 20..300 */
    unsigned n = bpm - 100 * h;
    unsigned t = n * 103u >> 10;
    if (h)
        *buf++ = '0' + h;
    *buf++ = '0' + t;
    *buf++ = '0' + (n - 10 * t);
    ztime_text(buf, " BPM");
}

/* Extract one decimal digit, at most nine subtractions. */
static inline char ztime_digit(unsigned *n, unsigned place)
{
    char digit = '0';
    while (*n >= place) {
        *n -= place;
        ++digit;
    }
    return digit;
}

/* Tempo master views, from the same 20..300 integer BPM as the DSP. */
static inline void ztime_hz(char *buf, unsigned bpm)
{
    /* Rounded BPM * 1000 / 60 = floor((50 * BPM + 1) / 3).
     * The reciprocal is exact for the bounded dividend (1001..15001). */
    unsigned mhz = (50u * bpm + 1u) * 10923u >> 15;
    *buf++ = ztime_digit(&mhz, 1000);
    *buf++ = '.';
    *buf++ = ztime_digit(&mhz, 100);
    *buf++ = ztime_digit(&mhz, 10);
    *buf++ = '0' + mhz;
    ztime_text(buf, " Hz");
}

static inline void ztime_ms(char *buf, unsigned bpm)
{
    unsigned n = 600000u + (bpm >> 1), period = 0;
    unsigned bit, d;
    /* Rounded tenths of a millisecond (2000..30000). Only 15 quotient
     * bits are needed; avoid a variable-divisor libgcc call on Blackfin. */
    for (bit = 1u << 14, d = bpm << 14; bit; bit >>= 1, d >>= 1) {
        if (n >= d) {
            n -= d;
            period |= bit;
        }
    }
    if (period >= 10000)
        *buf++ = ztime_digit(&period, 10000);
    *buf++ = ztime_digit(&period, 1000);
    *buf++ = ztime_digit(&period, 100);
    *buf++ = ztime_digit(&period, 10);
    *buf++ = '.';
    *buf++ = '0' + period;
    ztime_text(buf, " ms");
}

static inline void ztime_info(char *buf, zoib_result rv, enum ztime_status status, unsigned bpm)
{
    if (rv != ZOIB_OK) {
        ztime_text(buf, "unavailable");
        return;
    }
    switch (status) {
    case ZTIME_MATCH:
        if (bpm)
            ztime_bpm(buf, bpm);
        else
            ztime_text(buf, "waiting");
        break;
    case ZTIME_CONFLICT: ztime_text(buf, "conflict"); break;
    default: ztime_text(buf, "no transport"); break;
    }
}
#endif
