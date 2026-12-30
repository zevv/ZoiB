/* Names that ZoiB reads from /ZOIB: the stock display name of an entry,
 * the VFAT long name where one exists. Firmware and host use the same rule.
 * Writes take the same names; boot/fs.cc adds the rules of stock create.
 * Files of /ZOIB and SDMIDI transfers share one size limit. */
#ifndef ZNAME_H
#define ZNAME_H

enum {
    ZNAME_SIZE = 64,                    /* 63 bytes and the NUL */
    ZFILE_MAX_SIZE = 16 * 1024 * 1024   /* largest file ZoiB reads or writes */
};

static inline char zname_upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/* Bytes before the NUL, or ZNAME_SIZE if there is none in the first
 * ZNAME_SIZE bytes. */
static inline unsigned zname_length(const char *p)
{
    unsigned n = 0;
    while (n < ZNAME_SIZE && p[n]) ++n;
    return n;
}

/* 1 to 63 bytes, each 0x20..0x7e and none of / \ : * ? " < > |, the first
 * byte not '.', the last byte not ' '. */
static inline int zname_ok(const char *p, unsigned n)
{
    static const char bad[] = "/\\:*?\"<>|";
    if (!n || n >= ZNAME_SIZE || p[0] == '.' || p[n-1] == ' ') return 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (c < 0x20 || c > 0x7e) return 0;
        for (const char *b = bad; *b; ++b)
            if (c == (unsigned char)*b) return 0;
    }
    return 1;
}

/* The last bytes of name equal suffix without ASCII case. A null or empty
 * suffix matches every name. */
static inline int zname_suffix(const char *name, unsigned n, const char *suffix)
{
    unsigned k = 0;
    if (!suffix) return 1;
    while (suffix[k]) ++k;
    if (k > n) return 0;
    for (unsigned i = 0; i < k; ++i)
        if (zname_upper(name[n-k+i]) != zname_upper(suffix[i])) return 0;
    return 1;
}

#endif
