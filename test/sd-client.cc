/* A decoded fd must be closed, including on malformed metadata. */
#include <assert.h>
#include "internal.h"
#include "wire/sdmidi.h"
#include "test.h"

struct zoib_session {
    uint8_t frame[9];
    uint32_t size;
    unsigned closes;
    zoib_result close_result;
};
static zoib_session session;
static zoib_sd *sd;

unsigned reply_timeout(const zoib_session *s) { (void)s; return 100; }
zoib_result session_now_ms(const zoib_session *s, uint64_t *out)
{
    (void)s;
    *out = 0;
    return ZOIB_OK;
}
zoib_result session_delay_ms(const zoib_session *s, unsigned ms)
{
    (void)s; (void)ms;
    return ZOIB_EIO; /* No pending operations in this fixture. */
}

zoib_result request_with_origin(zoib_session *s, unsigned service, unsigned version, unsigned op,
                                const void *args, unsigned size, struct reply *out, bool *refused)
{
    assert(service == ZSD_SERVICE && version == ZSD_PROTO && refused);
    *refused = false;
    s->frame[0] = ZSD_DONE;
    if (op == (unsigned)SdOp::OpenR) {
        put32(s->frame + 1, 42);
        put32(s->frame + 5, s->size);
        *out = {s->frame, sizeof s->frame};
        return ZOIB_OK;
    }
    assert(op == (unsigned)SdOp::Close && size == 4 && get32((const uint8_t *)args) == 42);
    ++s->closes;
    *out = {s->frame, 1};
    return s->close_result;
}

static void setup(void *ctx)
{
    (void)ctx;
    session = (zoib_session){.size = 10, .close_result = ZOIB_EIO};
    assert(zoib_sd_create(&session, &sd) == ZOIB_OK);
}
static void teardown(void *ctx) { (void)ctx; zoib_sd_destroy(sd); }

TEST failed_close_prevents_publication(void)
{
    struct zoib_file file = {.size = 123};
    ASSERT_RC(ZOIB_EIO, zoib_sd_stat(sd, "A.BIN", &file));
    ASSERT_EQ_FMT(123u, file.size, "%u");
    ASSERT_EQ_FMT(1u, session.closes, "%u");
    PASS();
}

TEST malformed_size_still_closes(void)
{
    struct zoib_file file;
    session.size = ZOIB_SD_LIMIT + 1;
    ASSERT_RC(ZOIB_EBADMSG, zoib_sd_stat(sd, "A.BIN", &file));
    ASSERT_EQ_FMT(1u, session.closes, "%u");
    PASS();
}

TEST capacity_error_takes_precedence_over_close(void)
{
    size_t received = 1;
    ASSERT_RC(ZOIB_ELIMIT, zoib_sd_get(sd, "A.BIN", nullptr, 0, &received));
    ASSERT_EQ_FMT((size_t)0, received, "%zu");
    ASSERT_EQ_FMT(1u, session.closes, "%u");
    PASS();
}

SUITE(sd_client)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(failed_close_prevents_publication);
    RUN_TEST(malformed_size_still_closes);
    RUN_TEST(capacity_error_takes_precedence_over_close);
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(sd_client);
    GREATEST_MAIN_END();
}
