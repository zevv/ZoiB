#ifndef ZSTEM_H
#define ZSTEM_H
#include "zint.h"

/* Preset ABI: opt[0] is the file action, [1..6] hold an eight-character
 * stem in little-endian six-bit groups, [7] is the FID. Zero = default. */
enum { ZSTEM_BYTES = 6 };
static const char zstem_alphabet[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";

static inline char zstem_upper(char c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* name is a bare filename; def and ext are uppercase, ext includes '.'. */
static inline int zstem_encode(const char *name, const char *def, const char *ext, uint8_t *key)
{
    unsigned n = 0;
    int same = 1;
    for (unsigned offset = 0; offset < ZSTEM_BYTES; offset += 3) {
        unsigned bits = 0;
        for (unsigned j = 0; j < 4 && *name != '.'; ++j) {
            char ch = zstem_upper(*name++);
            unsigned code = 1;
            while (zstem_alphabet[code] && zstem_alphabet[code] != ch) ++code;
            if (!zstem_alphabet[code]) return 0;
            if (same && ch != def[n]) same = 0;
            ++n;
            bits |= code << (6*j);
        }
        key[offset] = bits;
        key[offset+1] = bits >> 8;
        key[offset+2] = bits >> 16;
    }
    if (!n) return 0;
    while (*ext) if (zstem_upper(*name++) != *ext++) return 0;
    if (*name) return 0;
    if (same && def[n] == '.')
        for (unsigned i = 0; i < ZSTEM_BYTES; ++i) key[i] = 0;
    return 1;
}

static inline int zstem_decode(const uint8_t *key, const char *def, const char *ext, char *out)
{
    unsigned n = 0;
    for (unsigned group = 0; group < ZSTEM_BYTES/3; ++group, key += 3) {
        unsigned bits = key[0] | key[1]<<8 | key[2]<<16;
        for (unsigned j = 0; j < 4; ++j) {
            unsigned code = (bits >> (6*j)) & 63;
            if (!code) continue;
            if (n != 4*group+j || code >= sizeof zstem_alphabet-1) return 0;
            out[n++] = zstem_alphabet[code];
        }
    }
    const char *suffix = n ? ext : def;
    while (*suffix) out[n++] = *suffix++;
    out[n] = 0;
    return 1;
}
#endif
