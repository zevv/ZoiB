/* Bounded zlib chunk decode for SD files and unpublished RAM uploads. */
#ifndef ZTRANSFER_H
#define ZTRANSFER_H

#include "zoia.h"
#include "wire/zlink.h"
#include "wire/zchunk.h"

struct ztransfer_stream {
    const uint8_t *next_in;
    unsigned avail_in, total_in;
    uint8_t *next_out;
    unsigned avail_out, total_out;
    const char *msg;
    void *state;
    void *(*alloc)(void *, unsigned, unsigned);
    void (*free)(void *, void *);
    void *opaque;
    int data_type;
    uint32_t adler, reserved;
};

#ifdef ZOIB_HOST
int zsd_test_inflate_init(struct ztransfer_stream *);
int zsd_test_inflate(struct ztransfer_stream *, int);
int zsd_test_inflate_end(struct ztransfer_stream *);
uint32_t zsd_test_adler(uint32_t, const uint8_t *, unsigned);
#define ztransfer_init zsd_test_inflate_init
#define ztransfer_inflate zsd_test_inflate
#define ztransfer_end zsd_test_inflate_end
#define ztransfer_adler zsd_test_adler
#else
#define ztransfer_init mz_inflate_init
#define ztransfer_inflate mz_inflate
#define ztransfer_end mz_inflate_end
#define ztransfer_adler mz_adler32
ZOIB_ASSERT(sizeof(struct ztransfer_stream) == 56, ztransfer_stream_size);
#endif

/* The caller owns disjoint buffers. Decoding can change out on failure;
 * use its bytes only after a successful decode and checksum check.
 * If supplied, expected is the caller's independent Adler-32. A mismatch
 * after successful inflate returns EINTEGRITY with expected, EDECODE without it. */
static inline zoib_result ztransfer_inflate_checked(const uint8_t *in, unsigned encoded,
                                                    uint8_t *out, unsigned raw,
                                                    const uint32_t *expected)
{
    if (!encoded || encoded >= raw || raw > ZTRANSFER_CHUNK) {
        return ZOIB_EDECODE;
    }
    struct ztransfer_stream z = {0};
    z.next_in = in;
    z.avail_in = encoded;
    z.next_out = out;
    z.avail_out = raw;
    if (ztransfer_init(&z) != 0) {
        return ZOIB_ENOMEM;
    }
    int status = ztransfer_inflate(&z, 4); /* MZ_FINISH */
    unsigned n = z.total_in, m = z.total_out;
    uint32_t sum = z.adler;
    if (ztransfer_end(&z) != 0 || status != 1 || n != encoded || m != raw) {
        return ZOIB_EDECODE;
    }
    if ((expected && sum != *expected) || ztransfer_adler(1, out, raw) != sum) {
        return expected ? ZOIB_EINTEGRITY : ZOIB_EDECODE;
    }
    return ZOIB_OK;
}

static inline zoib_result ztransfer_inflate_chunk(const uint8_t *in, unsigned encoded,
                                                  uint8_t *out, unsigned raw)
{
    return ztransfer_inflate_checked(in, encoded, out, raw, 0);
}

static inline zoib_result ztransfer_decode(const uint8_t *in, unsigned encoded,
                                           uint8_t *out, unsigned raw, uint32_t adler)
{
    return ztransfer_inflate_checked(in, encoded, out, raw, &adler);
}

#endif
