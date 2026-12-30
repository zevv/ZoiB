/* SDMIDI service (service.cc), for those who change it: request parsing,
 * name rules, list paging, the read and write sequences and tickets, on
 * fake/sdfs.h. Compressed uploads inflate through fake/transfer.h. */
#include <stdio.h>
#include "test.h"
#include "fake/sdfs.h"
#include "fake/transfer.h"
#include "../src/firmware/packages/service/sdmidi/service.cc"

static uint8_t msg[ZL_MAX_PAYLOAD];
static unsigned reply;
static uint8_t bytes[FAKE_SDFS_BYTES];

static void setup(void *udata)
{
    (void)udata;
    s = {};
    zsd_fs = &fake_sdfs_api;
    fake_sdfs_reset();
    memset(msg, 0, sizeof msg);
    reply = 0;
    for (unsigned i = 0; i < sizeof bytes; ++i) bytes[i] = (uint8_t)(i * 7 + i / 256);
}

/* Send [ZSD_PROTO, op, args] to the service. The reply replaces msg. */
static zoib_result send(SdOp op, const uint8_t *args, unsigned n)
{
    msg[0] = ZSD_PROTO;
    msg[1] = (uint8_t)op;
    if (n) memcpy(msg + 2, args, n);
    reply = ~0u;
    return sd_command(msg, n + 2, &reply);
}

static zoib_result open_file(SdOp op, const char *name)
{
    return send(op, (const uint8_t *)name, strlen(name));
}

static zoib_result list(unsigned first)
{
    uint8_t a[2];
    zput_le(a, first, 2);
    return send(SdOp::List, a, sizeof a);
}

static zoib_result status(unsigned ticket)
{
    uint8_t a[4];
    zput_le(a, ticket, 4);
    return send(SdOp::Status, a, sizeof a);
}

static zoib_result close_file(unsigned fd)
{
    uint8_t a[4];
    zput_le(a, fd, 4);
    return send(SdOp::Close, a, sizeof a);
}

static zoib_result commit(unsigned id)
{
    uint8_t a[4];
    zput_le(a, id, 4);
    return send(SdOp::Commit, a, sizeof a);
}

static zoib_result seek(unsigned fd, unsigned offset)
{
    uint8_t a[8];
    zput_le(zput_le(a, fd, 4), offset, 4);
    return send(SdOp::Seek, a, sizeof a);
}

static zoib_result read_at(unsigned fd, unsigned offset, unsigned n)
{
    uint8_t a[10];
    zput_le(zput_le(zput_le(a, fd, 4), offset, 4), n, 2);
    return send(SdOp::Read, a, sizeof a);
}

static zoib_result fetch(unsigned id, unsigned offset)
{
    uint8_t a[6];
    zput_le(zput_le(a, id, 4), offset, 2);
    return send(SdOp::Fetch, a, sizeof a);
}

static zoib_result begin(unsigned fd, unsigned offset, unsigned raw, unsigned encoded, unsigned sum)
{
    uint8_t a[16];
    zput_le(zput_le(zput_le(zput_le(zput_le(a, fd, 4), offset, 4), raw, 2), encoded, 2), sum, 4);
    return send(SdOp::WriteBegin, a, sizeof a);
}

static zoib_result data(unsigned id, unsigned offset, const uint8_t *p, unsigned n)
{
    uint8_t a[6 + ZSD_FRAGMENT];
    memcpy(zput_le(zput_le(a, id, 4), offset, 2), p, n);
    return send(SdOp::Data, a, 6 + n);
}

static unsigned word(unsigned at, unsigned n) { return zget_le(msg + at, n); }

/* The reply is [PENDING][ticket]. */
static enum greatest_test_res queued(unsigned *ticket)
{
    ASSERT_EQ(5u, reply);
    ASSERT_EQ(ZSD_PENDING, msg[0]);
    *ticket = word(1, 4);
    ASSERT(*ticket);
    PASS();
}

/* STATUS until the job is done; the reply is [DONE][result...]. */
static enum greatest_test_res complete(unsigned ticket)
{
    do {
        ASSERT_RC(ZOIB_OK, status(ticket));
        ASSERT(reply >= 1);
    } while (msg[0] == ZSD_PENDING && word(1, 4) == ticket);
    ASSERT_EQ(ZSD_DONE, msg[0]);
    PASS();
}

/* Open name to completion and return its fd. */
static enum greatest_test_res opened(SdOp op, const char *name, unsigned *fd)
{
    ASSERT_RC(ZOIB_OK, open_file(op, name));
    CHECK_CALL(queued(fd));
    CHECK_CALL(complete(*fd));
    ASSERT_EQ(9u, reply);
    ASSERT_EQ(*fd, word(1, 4));
    PASS();
}

/* A file in /ZOIB with the first size test bytes. */
static void add_file(const char *name, unsigned size)
{
    fake_sdfs_add(name)->size = size;
    memcpy(fake_sdfs.data, bytes, size);
}

/* Upload p in fragments as transfer id. */
static enum greatest_test_res upload(unsigned id, const uint8_t *p, unsigned n)
{
    for (unsigned at = 0; at < n; at += ZSD_FRAGMENT) {
        unsigned k = n - at < ZSD_FRAGMENT ? n - at : ZSD_FRAGMENT;
        ASSERT_RC(ZOIB_OK, data(id, at, p + at, k));
        ASSERT_EQ(0u, reply);
    }
    PASS();
}

/* Requests */

TEST empty_oversized_or_opless_requests_are_invalid(void)
{
    msg[0] = ZSD_PROTO;
    ASSERT_RC(ZOIB_EINVAL, sd_command(msg, 0, &reply));
    ASSERT_RC(ZOIB_EINVAL, sd_command(msg, ZL_MAX_PAYLOAD + 1, &reply));
    ASSERT_RC(ZOIB_EINVAL, sd_command(msg, 1, &reply));
    PASS();
}

TEST wrong_version_is_reported_without_op(void)
{
    msg[0] = ZSD_PROTO - 1;
    ASSERT_RC(ZOIB_EVERSION, sd_command(msg, 1, &reply));
    msg[0] = ZSD_PROTO + 1;
    msg[1] = (uint8_t)SdOp::List;
    ASSERT_RC(ZOIB_EVERSION, sd_command(msg, 4, &reply));
    PASS();
}

TEST unknown_op_is_not_supported(void)
{
    ASSERT_RC(ZOIB_ENOTSUP, send((SdOp)0, 0, 0));
    ASSERT_RC(ZOIB_ENOTSUP, send((SdOp)((int)SdOp::Remove + 1), 0, 0));
    PASS();
}

/* Each op with one byte too few and one too many, before any state check. */
TEST wrong_argument_lengths_are_invalid(void)
{
    static const struct { SdOp op; unsigned n; } exact[] = {
        { SdOp::List, 2 }, { SdOp::Close, 4 }, { SdOp::Commit, 4 }, { SdOp::Status, 4 },
        { SdOp::Seek, 8 }, { SdOp::Read, 10 }, { SdOp::Fetch, 6 }, { SdOp::WriteBegin, 16 },
    };
    uint8_t a[ZL_MAX_PAYLOAD] = { 0 };
    for (unsigned i = 0; i < sizeof exact / sizeof exact[0]; ++i) {
        ASSERT_RC(ZOIB_EINVAL, send(exact[i].op, a, exact[i].n - 1));
        ASSERT_RC(ZOIB_EINVAL, send(exact[i].op, a, exact[i].n + 1));
    }
    ASSERT_RC(ZOIB_EINVAL, send(SdOp::Data, a, 6));
    ASSERT_RC(ZOIB_EINVAL, send(SdOp::Data, a, 6 + ZSD_FRAGMENT + 1));
    ASSERT_RC(ZOIB_EINVAL, send(SdOp::OpenR, a, 0));
    ASSERT_RC(ZOIB_EINVAL, send(SdOp::OpenX, a, ZNAME_SIZE));
    ASSERT_EQ(0, fake_sdfs.lists);
    ASSERT_EQ(0, fake_sdfs.files);
    PASS();
}

TEST names_outside_the_rule_are_invalid_up_to_63_bytes_reach_sdfs(void)
{
    static const char *const names[] = { ".HIDDEN", "TRAIL ", "A/B", "A:B", "A*", "TAB\t" };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; ++i)
        ASSERT_RC(ZOIB_EINVAL, open_file(SdOp::OpenR, names[i]));
    ASSERT_RC(ZOIB_EINVAL, send(SdOp::OpenW, (const uint8_t *)"A\0B", 3));
    ASSERT_EQ(0, fake_sdfs.files);
    char name[ZNAME_SIZE];
    memset(name, 'N', sizeof name - 1);
    name[sizeof name - 1] = 0;
    ASSERT_RC(ZOIB_ENOENT, open_file(SdOp::OpenR, name));
    ASSERT_EQ(1, fake_sdfs.files);
    ASSERT_STR_EQ(name, s.name);
    PASS();
}

/* Listing */

static enum greatest_test_res page(unsigned first, unsigned count, unsigned end)
{
    unsigned ticket;
    ASSERT_RC(ZOIB_OK, list(first));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(count, msg[1]);
    ASSERT_EQ(end, msg[2]);
    PASS();
}

TEST list_pages_through_the_directory(void)
{
    char name[16];
    for (unsigned i = 0; i < 12; ++i) {
        snprintf(name, sizeof name, "F%02u.ZIR", i);
        add_file(name, i);
    }
    CHECK_CALL(page(0, 5, 0));
    ASSERT_EQ(ZSD_LIST_HEADER + 5 * (5 + 7), reply);
    ASSERT_EQ(0u, word(3, 4));
    ASSERT_EQ(7, msg[7]);
    ASSERT_MEM_EQ("F00.ZIR", msg + 8, 7);
    CHECK_CALL(page(5, 5, 0));
    ASSERT_EQ(5u, word(3, 4));
    ASSERT_MEM_EQ("F05.ZIR", msg + 8, 7);
    CHECK_CALL(page(10, 2, 1));
    ASSERT_MEM_EQ("F11.ZIR", msg + 3 + 12 + 5, 7);
    PASS();
}

TEST full_last_page_ends_on_the_next(void)
{
    for (unsigned i = 0; i < ZSD_PAGE; ++i) add_file("SAME.BIN", 0);
    CHECK_CALL(page(0, ZSD_PAGE, 0));
    CHECK_CALL(page(ZSD_PAGE, 0, 1));
    ASSERT_EQ(ZSD_LIST_HEADER, reply);
    PASS();
}

/* Two records of 45 bytes do not fit one reply. */
TEST record_that_does_not_fit_moves_to_next_page(void)
{
    add_file("A Long Name Of Forty Bytes Exactly 01.ZIR", 0);
    add_file("A Long Name Of Forty Bytes Exactly 02.ZIR", 0);
    CHECK_CALL(page(0, 1, 0));
    CHECK_CALL(page(1, 1, 1));
    ASSERT_MEM_EQ("A Long Name Of Forty Bytes Exactly 02.ZIR", msg + 8, 40);
    PASS();
}

/* Reading */

TEST open_returns_ticket_as_fd_and_size(void)
{
    unsigned fd;
    add_file("A.BIN", 200);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_EQ(200u, word(5, 4));
    ASSERT_STR_EQ("A.BIN", fake_sdfs.file->name);
    ASSERT_EQ(ZSD_FS_READ, fake_sdfs.mode);
    PASS();
}

TEST read_fetches_fragments_in_order(void)
{
    unsigned fd, id;
    uint8_t got[200];
    add_file("A.BIN", sizeof got);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, read_at(fd, 0, sizeof got));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_EQ(11u, reply);
    ASSERT_EQ(id, word(1, 4));
    ASSERT_EQ(sizeof got, word(5, 2));
    ASSERT_EQ(adler32(1, bytes, sizeof got), word(7, 4));
    for (unsigned at = 0; at < sizeof got; at += reply) {
        ASSERT_RC(ZOIB_OK, fetch(id, at));
        ASSERT_EQ(at + ZSD_FRAGMENT < sizeof got ? ZSD_FRAGMENT : sizeof got - at, reply);
        memcpy(got + at, msg, reply);
    }
    ASSERT_MEM_EQ(bytes, got, sizeof got);
    ASSERT_RC(ZOIB_ETICKET, fetch(id, sizeof got));
    PASS();
}

TEST read_continues_at_the_position(void)
{
    unsigned fd, id;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, read_at(fd, 50, 10));
    ASSERT_RC(ZOIB_OK, seek(fd, 50));
    ASSERT_RC(ZOIB_OK, read_at(fd, 50, 80));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_EQ(50u, word(5, 2));
    ASSERT_RC(ZOIB_OK, fetch(id, 0));
    ASSERT_MEM_EQ(bytes + 50, msg, 50);
    PASS();
}

TEST read_of_zero_or_more_than_a_chunk_is_invalid(void)
{
    unsigned fd;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, read_at(fd, 0, 0));
    ASSERT_RC(ZOIB_EINVAL, read_at(fd, 0, ZSD_CHUNK + 1));
    ASSERT_RC(ZOIB_EINVAL, seek(fd, 101));
    PASS();
}

TEST fetch_at_wrong_offset_is_invalid(void)
{
    unsigned fd, id;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, read_at(fd, 0, 100));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_RC(ZOIB_EINVAL, fetch(id, 1));
    ASSERT_RC(ZOIB_OK, fetch(id, 0));
    ASSERT_RC(ZOIB_EINVAL, fetch(id, 0));
    PASS();
}

TEST close_ends_the_fd(void)
{
    unsigned fd, ticket;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(1u, reply);
    ASSERT_EQ(0, fake_sdfs.file);
    ASSERT_RC(ZOIB_ETICKET, read_at(fd, 0, 10));
    ASSERT_RC(ZOIB_ETICKET, close_file(fd));
    PASS();
}

TEST close_during_fetch_is_accepted(void)
{
    unsigned fd, id, ticket;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, read_at(fd, 0, 100));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_RC(ZOIB_EBUSY, seek(fd, 0));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_RC(ZOIB_ETICKET, fetch(id, 0));
    PASS();
}

/* Writing */

TEST raw_upload_is_written_on_commit(void)
{
    unsigned fd, id, ticket;
    CHECK_CALL(opened(SdOp::OpenX, "NEW.BIN", &fd));
    ASSERT_EQ(0u, word(5, 4));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 100, 100, adler32(1, bytes, 100)));
    ASSERT_EQ(4u, reply);
    id = word(0, 4);
    CHECK_CALL(upload(id, bytes, 100));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    ASSERT_EQ(id, ticket);
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(3u, reply);
    ASSERT_EQ(100u, word(1, 2));
    ASSERT_EQ(100u, fake_sdfs_find("NEW.BIN")->size);
    ASSERT_MEM_EQ(bytes, fake_sdfs.data, 100);
    PASS();
}

TEST compressed_upload_is_inflated(void)
{
    unsigned fd, id, ticket;
    uint8_t raw[1000], packed[1100];
    uLongf n = sizeof packed;
    for (unsigned i = 0; i < sizeof raw; ++i) raw[i] = (uint8_t)(i % 10);
    ASSERT_EQ(Z_OK, compress(packed, &n, raw, sizeof raw));
    ASSERT(n < sizeof raw);
    CHECK_CALL(opened(SdOp::OpenW, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, sizeof raw, n, adler32(1, raw, sizeof raw)));
    id = word(0, 4);
    CHECK_CALL(upload(id, packed, n));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(sizeof raw, word(1, 2));
    ASSERT_MEM_EQ(raw, fake_sdfs.data, sizeof raw);
    PASS();
}

TEST upload_with_wrong_checksum_writes_nothing(void)
{
    unsigned fd, id, ticket;
    CHECK_CALL(opened(SdOp::OpenW, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 100, 100, adler32(1, bytes, 100) + 1));
    id = word(0, 4);
    CHECK_CALL(upload(id, bytes, 100));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    ASSERT_RC(ZOIB_EINTEGRITY, status(ticket));
    ASSERT_EQ(0u, fake_sdfs_find("NEW.BIN")->size);
    ASSERT_RC(ZOIB_ETICKET, status(ticket));
    PASS();
}

TEST data_out_of_order_is_invalid(void)
{
    unsigned fd, id;
    CHECK_CALL(opened(SdOp::OpenW, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 100, 100, 0));
    id = word(0, 4);
    ASSERT_RC(ZOIB_EINVAL, data(id, 10, bytes, 10));
    ASSERT_RC(ZOIB_EINVAL, commit(id));
    ASSERT_RC(ZOIB_OK, data(id, 0, bytes, 60));
    ASSERT_RC(ZOIB_EINVAL, data(id, 60, bytes, 41));
    ASSERT_RC(ZOIB_ETICKET, data(id + 1, 60, bytes, 40));
    PASS();
}

TEST begin_needs_a_writable_fd_at_its_position(void)
{
    unsigned fd, ticket;
    add_file("A.BIN", 10);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, 10, 10, 0));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    CHECK_CALL(opened(SdOp::OpenW, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, seek(fd, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 1, 10, 10, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, 10, 11, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, 10, 0, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, ZSD_CHUNK + 1, 10, 0));
    PASS();
}

TEST failed_write_refuses_more_writes(void)
{
    unsigned fd, id, ticket;
    CHECK_CALL(opened(SdOp::OpenW, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 10, 10, adler32(1, bytes, 10)));
    id = word(0, 4);
    CHECK_CALL(upload(id, bytes, 10));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    fake_sdfs.poll_rc = ZOIB_EIO;
    ASSERT_RC(ZOIB_OK, status(ticket));  /* decoded, write started */
    ASSERT_RC(ZOIB_EIO, status(ticket));
    ASSERT_RC(ZOIB_ESTALE, begin(fd, 0, 10, 10, 0));
    PASS();
}

/* Tickets */

TEST status_needs_the_current_ticket(void)
{
    unsigned fd, ticket;
    add_file("A.BIN", 10);
    ASSERT_RC(ZOIB_ETICKET, status(0));
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_ETICKET, status(fd));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    ASSERT_RC(ZOIB_ETICKET, status(fd));
    ASSERT_RC(ZOIB_ETICKET, status(0));
    CHECK_CALL(complete(ticket));
    PASS();
}

TEST file_requests_need_the_open_fd(void)
{
    unsigned fd;
    add_file("A.BIN", 10);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_ETICKET, read_at(fd + 1, 0, 10));
    ASSERT_RC(ZOIB_ETICKET, seek(fd + 1, 0));
    ASSERT_RC(ZOIB_ETICKET, close_file(fd + 1));
    ASSERT_RC(ZOIB_ETICKET, begin(fd + 1, 0, 10, 10, 0));
    PASS();
}

TEST one_job_and_one_open_file_at_a_time(void)
{
    unsigned ticket, fd;
    add_file("A.BIN", 10);
    fake_sdfs.pending = 1;
    ASSERT_RC(ZOIB_OK, list(0));
    CHECK_CALL(queued(&ticket));
    ASSERT_RC(ZOIB_EBUSY, open_file(SdOp::OpenR, "A.BIN"));
    ASSERT_RC(ZOIB_EBUSY, list(0));
    ASSERT_RC(ZOIB_OK, status(ticket));
    ASSERT_EQ(ZSD_PENDING, msg[0]);
    ASSERT_EQ(ticket, word(1, 4));
    CHECK_CALL(complete(ticket));
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EBUSY, open_file(SdOp::OpenR, "A.BIN"));
    ASSERT_RC(ZOIB_EBUSY, list(0));
    PASS();
}

TEST remove_needs_no_open_fd_and_returns_nothing(void)
{
    unsigned fd, ticket;
    add_file("A.BIN", 10);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EBUSY, open_file(SdOp::Remove, "A.BIN"));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_RC(ZOIB_OK, open_file(SdOp::Remove, "A.BIN"));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(1u, reply);
    ASSERT_EQ(0u, s.fd);
    ASSERT_EQ(0, fake_sdfs.file);
    ASSERT_RC(ZOIB_ENOENT, open_file(SdOp::Remove, "B.BIN"));
    PASS();
}

TEST tickets_are_not_reused(void)
{
    unsigned fd, second, ticket;
    add_file("A.BIN", 10);
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    CHECK_CALL(opened(SdOp::OpenR, "A.BIN", &second));
    ASSERT(second > ticket && ticket > fd);
    PASS();
}

TEST quarantine_stops_the_service(void)
{
    unsigned ticket;
    add_file("A.BIN", 10);
    ASSERT_RC(ZOIB_OK, open_file(SdOp::OpenR, "A.BIN"));
    CHECK_CALL(queued(&ticket));
    fake_sdfs.poll_rc = ZOIB_EQUARANTINED;
    ASSERT_RC(ZOIB_EQUARANTINED, status(ticket));
    int files = fake_sdfs.files;
    ASSERT_RC(ZOIB_EQUARANTINED, list(0));
    ASSERT_RC(ZOIB_EQUARANTINED, open_file(SdOp::OpenR, "A.BIN"));
    ASSERT_RC(ZOIB_EINVAL, send(SdOp::List, 0, 0));  /* arguments first */
    ASSERT_EQ(files, fake_sdfs.files);
    ASSERT_EQ(0, fake_sdfs.lists);
    PASS();
}

SUITE(requests)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(empty_oversized_or_opless_requests_are_invalid);
    RUN_TEST(wrong_version_is_reported_without_op);
    RUN_TEST(unknown_op_is_not_supported);
    RUN_TEST(wrong_argument_lengths_are_invalid);
    RUN_TEST(names_outside_the_rule_are_invalid_up_to_63_bytes_reach_sdfs);
}

SUITE(listing)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(list_pages_through_the_directory);
    RUN_TEST(full_last_page_ends_on_the_next);
    RUN_TEST(record_that_does_not_fit_moves_to_next_page);
}

SUITE(reading)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(open_returns_ticket_as_fd_and_size);
    RUN_TEST(read_fetches_fragments_in_order);
    RUN_TEST(read_continues_at_the_position);
    RUN_TEST(read_of_zero_or_more_than_a_chunk_is_invalid);
    RUN_TEST(fetch_at_wrong_offset_is_invalid);
    RUN_TEST(close_ends_the_fd);
    RUN_TEST(close_during_fetch_is_accepted);
}

SUITE(writing)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(raw_upload_is_written_on_commit);
    RUN_TEST(compressed_upload_is_inflated);
    RUN_TEST(upload_with_wrong_checksum_writes_nothing);
    RUN_TEST(data_out_of_order_is_invalid);
    RUN_TEST(begin_needs_a_writable_fd_at_its_position);
    RUN_TEST(failed_write_refuses_more_writes);
}

SUITE(tickets)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(status_needs_the_current_ticket);
    RUN_TEST(file_requests_need_the_open_fd);
    RUN_TEST(one_job_and_one_open_file_at_a_time);
    RUN_TEST(remove_needs_no_open_fd_and_returns_nothing);
    RUN_TEST(tickets_are_not_reused);
    RUN_TEST(quarantine_stops_the_service);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(requests);
    RUN_SUITE(listing);
    RUN_SUITE(reading);
    RUN_SUITE(writing);
    RUN_SUITE(tickets);
    GREATEST_MAIN_END();
}
