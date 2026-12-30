/* Inventory validation must not reorder callbacks or expose a valid prefix. */
#include "internal.h"
#include "wire/monitor.h"
#include "test.h"
#include <assert.h>

struct zoib_session {
    uint8_t frame[ZMON_STATUS_BYTES];
    char last_name;
    unsigned last_base, visits;
};

zoib_result request_with_origin(zoib_session *s, unsigned service, unsigned version, unsigned op,
                                const void *args, unsigned size, struct reply *out, bool *refused)
{
    assert(service == ZMON_SERVICE && version == ZMON_PROTO && !refused);
    uint8_t *p = s->frame;
    memset(p, 0, sizeof s->frame);
    if (op == ZMON_STATUS) {
        memcpy(p, "0541", 4);
        put32(p + 56, 0x1000);
        put32(p + 60, 0x2000);
        *out = {p, ZMON_STATUS_BYTES};
    } else {
        assert(op == ZMON_ACTIVE && size == 4);
        unsigned i = get32((const uint8_t *)args);
        assert(i <= 3);
        p[0] = i < 2 ? "CA"[i] : s->last_name;
        memcpy(p + 8, "module", 6);
        put32(p + 16, i == 0 ? 0x1100 : i == 1 ? 0x1000 : s->last_base);
        put32(p + 20, 64);
        *out = {p, i == 3 ? 0u : ZMON_ACTIVE_BYTES};
    }
    return ZOIB_OK;
}

static zoib_result visit(void *ctx, const struct zoib_live_package *item)
{
    zoib_session *s = (zoib_session *)ctx;
    return item->name.text[0] == "CAB"[s->visits++] ? ZOIB_OK : ZOIB_EIO;
}

TEST publishes_in_device_order(void)
{
    zoib_session s = {.last_name = 'B', .last_base = 0x1040};
    ASSERT_RC(ZOIB_OK, zoib_packages(&s, visit, &s));
    ASSERT_EQ_FMT(3u, s.visits, "%u");
    PASS();
}

TEST rejects_duplicate_name_or_overlapping_range_before_first_visit(void)
{
    zoib_session s = {.last_name = 'C', .last_base = 0x1040};
    ASSERT_RC(ZOIB_EBADMSG, zoib_packages(&s, visit, &s));
    ASSERT_EQ_FMT(0u, s.visits, "%u");
    s.last_name = 'B';
    s.last_base = 0x1020;
    ASSERT_RC(ZOIB_EBADMSG, zoib_packages(&s, visit, &s));
    ASSERT_EQ_FMT(0u, s.visits, "%u");
    PASS();
}

SUITE(inventory)
{
    RUN_TEST(publishes_in_device_order);
    RUN_TEST(rejects_duplicate_name_or_overlapping_range_before_first_visit);
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(inventory);
    GREATEST_MAIN_END();
}
