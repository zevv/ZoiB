/* PARAMS arrives in pedal order but the SDK visits in address order. */
#include "patch/snapshot.h"
#include "test.h"
#include <zlib.h>

struct zoib_session { reply params; };

zoib_result request_with_origin(zoib_session *s, unsigned service, unsigned version, unsigned op,
                                const void *, unsigned, reply *out, bool *)
{
    if (service != ZPM_SERVICE || version != ZPM_PROTO) return ZOIB_EINVAL;
    static uint8_t header[10];
    auto data = s->params;
    switch ((PatchOp)op) {
    case PatchOp::Params:
        put32(header, 1);
        put16(header + 4, data.size);
        put32(header + 6, adler32(1, data.data, data.size));
        *out = {header, sizeof header};
        return ZOIB_OK;
    case PatchOp::Read:
        *out = {header + 4, 2};
        return ZOIB_OK;
    case PatchOp::Fetch:
        *out = data;
        return ZOIB_OK;
    default: return ZOIB_EINVAL;
    }
}

TEST fingerprint_precedes_sorting(void)
{
    const uint8_t data[] = {
        0, 0x34, 0x12, 0, 5, 0, 0, 0, 0,
        1, 0x10, 0x27, 0, 1, 0, 0, 5, 0, 0, 0, 0, 0
    };
    zoib_session s{{data, sizeof data}};
    zoib_patch *patch;
    ASSERT_RC(ZOIB_OK, zoib_patch_create(&s, &patch));
    unsigned n = 0;
    auto visit = [](void *ctx, const zoib_parameter *p) {
        auto &i = *static_cast<unsigned *>(ctx);
        return p->address.cable == (i++ == 0) ? ZOIB_OK : ZOIB_EBADMSG;
    };
    uint32_t hash;
    ASSERT_RC(ZOIB_OK, zoib_patch_params_with_hash(patch, visit, &n, &hash));
    ASSERT_EQ(2u, n);
    ASSERT_EQ(0xd57fedfau, hash); // 34 12 10 27 00 00, as in OBSERVE
    s.params.size--; // A truncated last label must not publish the first value or a hash.
    hash = 42;
    ASSERT_RC(ZOIB_EBADMSG, zoib_patch_params_with_hash(patch, visit, &n, &hash));
    ASSERT_EQ(42u, hash);
    s.params.size = 0;
    ASSERT_RC(ZOIB_OK, zoib_patch_params_with_hash(patch, visit, &n, &hash));
    ASSERT_EQ(2u, n);
    ASSERT_EQ(2166136261u, hash);
    zoib_patch_destroy(patch);
    PASS();
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_TEST(fingerprint_precedes_sorting);
    GREATEST_MAIN_END();
}
