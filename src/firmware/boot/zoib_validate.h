#ifndef ZOIB_VALIDATE_H
#define ZOIB_VALIDATE_H

/* Stage0 only: stage1.h also reaches the legacy control API, which has its
 * own result names. Keep the shared envelope geometry in zoib.h. */
#include "zoib.h"
#include "zoib_result.h"

/* The caller passes a 4-byte aligned buffer. Do not read its header until
 * the reported length permits it; the envelope includes an instruction. */
static inline zoib_result zoib_validate(const struct zoib_header *h, unsigned n, const uint8_t *build_id,
                                        uint32_t (*adler32)(uint32_t, const uint8_t *, unsigned))
{
    const uint8_t *bytes = (const uint8_t *)h;
    zoib_result rv = ZOIB_OK;

    if (n < ZOIB_HEADER + 2 || n > ZOIB_CAPACITY || h->magic != ZOIB_MAGIC) {
        rv = ZOIB_EINVAL;
    }
    if (rv == ZOIB_OK && h->abi != ZOIB_ABI) {
        rv = ZOIB_ENOTSUP;
    }
    if (rv == ZOIB_OK && h->length != n) {
        rv = ZOIB_EINVAL;
    }
    if (rv == ZOIB_OK) {
        for (unsigned i = 0; i < sizeof h->build_id; ++i) {
            if (h->build_id[i] != build_id[i]) {
                rv = ZOIB_ESTALE;
                break;
            }
        }
    }
    if (rv == ZOIB_OK) {
        uint32_t adler = adler32(1, bytes, ZOIB_HEADER - 4);
        adler = adler32(adler, bytes + ZOIB_HEADER, n - ZOIB_HEADER);
        if (adler != h->adler) {
            rv = ZOIB_EBADMSG;
        }
    }
    return rv;
}

#endif
