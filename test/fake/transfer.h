/* Fake chunk inflater of ztransfer.h on the host: zlib streams and
 * Adler-32 in place of stock miniz. Include it once per runner. */
#ifndef TEST_FAKE_TRANSFER_H
#define TEST_FAKE_TRANSFER_H
#include <string.h>
#include <zlib.h>
#include "ztransfer.h"

static z_stream fake_inflater;

int zsd_test_inflate_init(struct ztransfer_stream *z)
{
    (void)z;
    memset(&fake_inflater, 0, sizeof fake_inflater);
    return inflateInit(&fake_inflater) == Z_OK ? 0 : -1;
}

int zsd_test_inflate(struct ztransfer_stream *z, int flush)
{
    fake_inflater.next_in = (Bytef *)z->next_in;
    fake_inflater.avail_in = z->avail_in;
    fake_inflater.next_out = z->next_out;
    fake_inflater.avail_out = z->avail_out;
    int rc = inflate(&fake_inflater, flush);
    z->total_in = fake_inflater.total_in;
    z->total_out = fake_inflater.total_out;
    z->adler = fake_inflater.adler;
    return rc;
}

int zsd_test_inflate_end(struct ztransfer_stream *z)
{
    (void)z;
    return inflateEnd(&fake_inflater) == Z_OK ? 0 : -1;
}

uint32_t zsd_test_adler(uint32_t sum, const uint8_t *p, unsigned n) { return adler32(sum, p, n); }

#endif
