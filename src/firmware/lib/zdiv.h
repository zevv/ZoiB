#ifndef ZDIV_H
#define ZDIV_H

/* Unsigned 32-bit quotient. d must be positive. Blackfin packages link
 * without libgcc, including its variable-divisor helper. */
static inline unsigned zudiv(unsigned n, unsigned d)
{
    unsigned q = 0;
    for (unsigned i = 32; i--;) {
        if ((n >> i) >= d) {
            n -= d << i;
            q |= 1u << i;
        }
    }
    return q;
}
#endif
