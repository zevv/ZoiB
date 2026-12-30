/* No pedal or MIDI port. Substitute the driver, keep real Windows events,
 * callbacks, buffer lifetimes and timed stdin. */
#define _WINMM_
#include "windows/winmm.cc"
#include "input.h"
#include <assert.h>
#include "test.h"

static unsigned queued, prepared, sent, output_resets;
static int fail_start, fail_add, fail_send;

MMRESULT WINAPI midiInOpen(HMIDIIN *in, UINT id, DWORD_PTR cb, DWORD_PTR ctx, DWORD flags)
{
    assert(id == 2 && cb == (DWORD_PTR)input_cb && flags == CALLBACK_FUNCTION);
    *in = (HMIDIIN)ctx;
    return 0;
}

MMRESULT WINAPI midiOutOpen(HMIDIOUT *out, UINT id, DWORD_PTR cb, DWORD_PTR ctx, DWORD flags)
{
    assert(id == 10 && cb == (DWORD_PTR)output_cb && flags == CALLBACK_FUNCTION);
    *out = (HMIDIOUT)ctx;
    return 0;
}

MMRESULT WINAPI midiInPrepareHeader(HMIDIIN in, MIDIHDR *h, UINT size)
{
    assert(in && size == sizeof *h && !h->dwFlags);
    h->dwFlags = MHDR_PREPARED;
    ++prepared;
    return 0;
}

MMRESULT WINAPI midiInAddBuffer(HMIDIIN in, MIDIHDR *h, UINT size)
{
    assert(in && size == sizeof *h && !h->dwBytesRecorded && h->dwFlags == MHDR_PREPARED);
    if (fail_add) {
        return MMSYSERR_ERROR;
    }
    h->dwFlags |= MHDR_INQUEUE;
    ++queued;
    return 0;
}

static void deliver(struct winmm *m, unsigned i, const char *bytes)
{
    MIDIHDR *h = &m->rx[i].header;
    assert(h->dwFlags & MHDR_INQUEUE);
    --queued;
    h->dwFlags = MHDR_PREPARED;
    h->dwBytesRecorded = strlen(bytes);
    memcpy(h->lpData, bytes, h->dwBytesRecorded);
    input_cb(m->in, MIM_LONGDATA, (DWORD_PTR)m, (DWORD_PTR)h, 0);
}

MMRESULT WINAPI midiInStart(HMIDIIN in)
{
    assert(in && queued == BUFFERS);
    return fail_start ? MMSYSERR_ERROR : MMSYSERR_NOERROR;
}
MMRESULT WINAPI midiInReset(HMIDIIN in)
{
    struct winmm *m = (winmm *)in;
    for (unsigned i = 0; i < BUFFERS; ++i) {
        if (m->rx[i].header.dwFlags & MHDR_INQUEUE) {
            deliver(m, i, "");
        }
    }
    return 0;
}
MMRESULT WINAPI midiInUnprepareHeader(HMIDIIN in, MIDIHDR *h, UINT size)
{
    assert(in && size == sizeof *h && h->dwFlags == MHDR_PREPARED);
    --prepared;
    h->dwFlags = 0;
    return 0;
}
MMRESULT WINAPI midiInClose(HMIDIIN in) { assert(in && !queued && !prepared); return 0; }
MMRESULT WINAPI midiOutClose(HMIDIOUT out)
{
    struct winmm *m = (winmm *)out;
    assert(!m->tx.header.dwFlags);
    return 0;
}
MMRESULT WINAPI midiOutShortMsg(HMIDIOUT out, DWORD msg) { assert(out && msg == 0x413fb1); return 0; }
MMRESULT WINAPI midiOutPrepareHeader(HMIDIOUT out, MIDIHDR *h, UINT n)
{
    assert(out && n == sizeof *h && !h->dwFlags);
    h->dwFlags = MHDR_PREPARED;
    return 0;
}
MMRESULT WINAPI midiOutUnprepareHeader(HMIDIOUT out, MIDIHDR *h, UINT n)
{
    assert(out && n == sizeof *h && (h->dwFlags & MHDR_PREPARED));
    assert(!(h->dwFlags & MHDR_INQUEUE));
    h->dwFlags = 0;
    return 0;
}
MMRESULT WINAPI midiOutLongMsg(HMIDIOUT out, MIDIHDR *h, UINT n)
{
    assert(out && n == sizeof *h && h->dwFlags == MHDR_PREPARED);
    assert(h->dwBufferLength == 3 && !memcmp(h->lpData, "\xf0\x01\xf7", 3));
    ++sent;
    if (fail_send) {
        h->dwFlags |= MHDR_INQUEUE; /* failure leaves acceptance ambiguous */
        return MMSYSERR_ERROR;
    }
    h->dwFlags |= MHDR_DONE;
    output_cb(out, MOM_DONE, (DWORD_PTR)out, (DWORD_PTR)h, 0);
    return 0;
}
MMRESULT WINAPI midiOutReset(HMIDIOUT out)
{
    struct winmm *m = (winmm *)out;
    MIDIHDR *h = &m->tx.header;
    assert(fail_send && h->dwFlags == (MHDR_PREPARED | MHDR_INQUEUE));
    assert(h->dwBufferLength == 3 && !memcmp(h->lpData, "\xf0\x01\xf7", 3));
    ++output_resets;
    h->dwFlags = MHDR_PREPARED | MHDR_DONE;
    output_cb(out, MOM_DONE, (DWORD_PTR)out, (DWORD_PTR)h, 0);
    return 0;
}

static struct midi midi;
static struct winmm *m;
static uint8_t bytes[10], msg[3];
static constexpr uint8_t short_msg[] = {0xb1, 63, 65};
static size_t received;
static HANDLE pipe_in, pipe_out;
static int platform_ready;
static size_t raw_written;

static void setup(void *udata)
{
    (void)udata;
    queued = prepared = sent = output_resets = 0;
    fail_start = fail_add = fail_send = 0;
    memcpy(msg, "\xf0\x01\xf7", 3);
    memset(bytes, 0, sizeof bytes);
    received = SIZE_MAX;
    m = nullptr;
}

/* One MIDI port life. Each stage names the state it ends in; replay(s)
 * leaves the state that the tests of stage s start from. */
enum class MidiStage {
    Opened,         /* winmm:2,10 is open */
    SysexSent,     /* a short message, then one SysEx */
    PartialRead,   /* two buffers delivered, two bytes read */
    AllRead,       /* the rest of both buffers read */
    EmptyRead,     /* an empty buffer timed out */
    Overflowed,     /* every buffer delivered, the read failed */
};

static enum greatest_test_res run_stage(MidiStage stage)
{
    switch (stage) {
    case MidiStage::Opened:
        ASSERT_RC(ZOIB_OK, midi_open(&midi, "winmm:2,10", 0));
        m = (winmm *)midi.io.context;
        break;
    case MidiStage::SysexSent:
        ASSERT_RC(ZOIB_OK, midi.io.send(m, short_msg, sizeof short_msg));
        ASSERT_RC(ZOIB_OK, midi.io.send(m, msg, sizeof msg));
        break;
    case MidiStage::PartialRead:
        deliver(m, 0, "abc");
        deliver(m, 1, "def");
        ASSERT_RC(ZOIB_OK, midi.io.receive(m, bytes, 2, 100, &received));
        break;
    case MidiStage::AllRead:
        ASSERT_RC(ZOIB_OK, midi.io.receive(m, bytes + 2, 8, 100, &received));
        ASSERT_RC(ZOIB_OK, midi.io.receive(m, bytes + 3, 7, 100, &received));
        break;
    case MidiStage::EmptyRead:
        deliver(m, 0, "");
        received = SIZE_MAX;
        ASSERT_RC(ZOIB_ETIMEDOUT, midi.io.receive(m, bytes, sizeof bytes, 10, &received));
        break;
    case MidiStage::Overflowed:
        for (unsigned i = 0; i < BUFFERS; ++i) {
            deliver(m, i, "x");
        }
        ASSERT_RC(ZOIB_EIO, midi.io.receive(m, bytes, sizeof bytes, 10, &received));
        break;
    }
    PASS();
}

/* Run every stage up to and including last. */
static enum greatest_test_res replay(MidiStage last)
{
    for (int i = (int)MidiStage::Opened; i <= (int)last; ++i) CHECK_CALL(run_stage((MidiStage)i));
    PASS();
}

TEST platform_initializes(void)
{
    ASSERT(platform_ready);
    PASS();
}

TEST stdout_write_is_complete(void)
{
    ASSERT_EQ_FMT((size_t)5, raw_written, "%zu");
    PASS();
}

TEST stream_clock_advances_over_delay(void)
{
    struct stream stream = {};
    struct zoib_io io;
    ASSERT_RC(ZOIB_OK, stream_open(&stream, "winmm:2,10", &io));
    uint64_t before, after;
    ASSERT_RC(ZOIB_OK, io.monotonic_ms(io.context, &before));
    ASSERT_RC(ZOIB_OK, io.delay_ms(io.context, 1));
    ASSERT_RC(ZOIB_OK, io.monotonic_ms(io.context, &after));
    ASSERT(after >= before);
    ASSERT_RC(ZOIB_OK, stream_close(&stream));
    PASS();
}

TEST open_rejects_missing_port(void)
{
    ASSERT_RC(ZOIB_EINVAL, midi_open(&midi, nullptr, 0));
    PASS();
}

TEST open_rejects_port_without_prefix(void)
{
    ASSERT_RC(ZOIB_EINVAL, midi_open(&midi, "2,10", 0));
    PASS();
}

TEST open_rejects_trailing_characters(void)
{
    ASSERT_RC(ZOIB_EINVAL, midi_open(&midi, "winmm:2,10x", 0));
    PASS();
}

TEST failed_start_releases_buffers(void)
{
    fail_start = 1;
    ASSERT_RC(ZOIB_EIO, midi_open(&midi, "winmm:2,10", 0));
    ASSERT_EQ_FMT(0u, queued, "%u");
    ASSERT_EQ_FMT(0u, prepared, "%u");
    PASS();
}

TEST short_message_is_sent(void)
{
    CHECK_CALL(replay(MidiStage::Opened));
    ASSERT_RC(ZOIB_OK, midi.io.send(m, short_msg, sizeof short_msg));
    PASS();
}

TEST sysex_is_sent_once(void)
{
    CHECK_CALL(replay(MidiStage::SysexSent));
    ASSERT_EQ_FMT(1u, sent, "%u");
    PASS();
}

TEST partial_read_keeps_rest_queued(void)
{
    CHECK_CALL(replay(MidiStage::PartialRead));
    ASSERT_EQ_FMT((size_t)2, received, "%zu");
    ASSERT_EQ_FMT(BUFFERS - 2u, queued, "%u");
    PASS();
}

TEST reads_end_at_buffer_boundaries(void)
{
    CHECK_CALL(replay(MidiStage::PartialRead));
    ASSERT_RC(ZOIB_OK, midi.io.receive(m, bytes + 2, 8, 100, &received));
    ASSERT_EQ_FMT((size_t)1, received, "%zu");
    ASSERT_RC(ZOIB_OK, midi.io.receive(m, bytes + 3, 7, 100, &received));
    ASSERT_EQ_FMT((size_t)3, received, "%zu");
    PASS();
}

TEST read_buffers_are_requeued_in_order(void)
{
    CHECK_CALL(replay(MidiStage::AllRead));
    ASSERT_MEM_EQ("abcdef", bytes, 6);
    ASSERT_EQ_FMT((unsigned)BUFFERS, queued, "%u");
    PASS();
}

TEST empty_buffer_times_out(void)
{
    CHECK_CALL(replay(MidiStage::EmptyRead));
    ASSERT_EQ_FMT(SIZE_MAX, received, "%zu");
    ASSERT_EQ_FMT((unsigned)BUFFERS, queued, "%u");
    PASS();
}

TEST full_queue_is_io_error(void)
{
    CHECK_CALL(replay(MidiStage::Overflowed));
    ASSERT_EQ_FMT(SIZE_MAX, received, "%zu");
    PASS();
}

TEST close_after_overflow_releases_buffers(void)
{
    CHECK_CALL(replay(MidiStage::Overflowed));
    ASSERT_RC(ZOIB_OK, midi.close(m));
    PASS();
}

/* A delivered buffer cannot go back to the driver. */
static enum greatest_test_res requeue_failed(void)
{
    CHECK_CALL(replay(MidiStage::Opened));
    deliver(m, 0, "x");
    fail_add = 1;
    ASSERT_RC(ZOIB_EIO, midi.io.receive(m, bytes, sizeof bytes, 10, &received));
    PASS();
}

TEST requeue_failure_is_io_error(void)
{
    CHECK_CALL(requeue_failed());
    ASSERT_EQ_FMT(SIZE_MAX, received, "%zu");
    PASS();
}

TEST close_after_requeue_failure_releases_buffers(void)
{
    CHECK_CALL(requeue_failed());
    fail_add = 0;
    ASSERT_RC(ZOIB_OK, midi.close(m));
    PASS();
}

/* The driver refuses a SysEx and leaves its acceptance ambiguous. */
static enum greatest_test_res send_failed(void)
{
    CHECK_CALL(replay(MidiStage::Opened));
    fail_send = 1;
    ASSERT_RC(ZOIB_EIO, midi.io.send(m, msg, sizeof msg));
    PASS();
}

TEST failed_send_is_io_error(void)
{
    CHECK_CALL(send_failed());
    ASSERT_EQ_FMT(1u, sent, "%u");
    PASS();
}

TEST send_after_ambiguous_failure_is_refused(void)
{
    CHECK_CALL(send_failed());
    msg[1] = 2;
    ASSERT_RC(ZOIB_EIO, midi.io.send(m, msg, sizeof msg));
    ASSERT_EQ_FMT(1u, sent, "%u");
    PASS();
}

TEST close_resets_ambiguous_output(void)
{
    CHECK_CALL(send_failed());
    msg[1] = 2;
    ASSERT_RC(ZOIB_EIO, midi.io.send(m, msg, sizeof msg));
    ASSERT_RC(ZOIB_OK, midi.close(m));
    ASSERT_EQ_FMT(1u, output_resets, "%u");
    PASS();
}

TEST input_read_rejects_null_buffer(void)
{
    unsigned count = INPUT_SIZE + 1;
    ASSERT_RC(ZOIB_EINVAL, input_read(nullptr, 10, &count));
    ASSERT_EQ_FMT(INPUT_SIZE + 1u, count, "%u");
    PASS();
}

TEST input_read_rejects_null_count(void)
{
    char buf[INPUT_SIZE];
    ASSERT_RC(ZOIB_EINVAL, input_read(buf, 10, nullptr));
    PASS();
}

/* The process owns one stdin. A timeout leaves ReadFile pending on that
 * same handle; the line and EOF must arrive on the original pipe. */
static enum greatest_test_res stdin_pipe(void)
{
    if (!pipe_in) {
        ASSERT(CreatePipe(&pipe_in, &pipe_out, nullptr, 0));
        ASSERT(SetStdHandle(STD_INPUT_HANDLE, pipe_in));
    }
    PASS();
}

TEST empty_stdin_times_out(void)
{
    char buf[INPUT_SIZE];
    unsigned count = INPUT_SIZE + 1;
    CHECK_CALL(stdin_pipe());
    for (unsigned i = 0; i < 2; ++i) {
        ASSERT_RC(ZOIB_ETIMEDOUT, input_read(buf, 10, &count));
        ASSERT_EQ_FMT(INPUT_SIZE + 1u, count, "%u");
    }
    PASS();
}

TEST stdin_line_is_read(void)
{
    char buf[INPUT_SIZE];
    unsigned count = INPUT_SIZE + 1;
    DWORD n;
    CHECK_CALL(stdin_pipe());
    ASSERT(WriteFile(pipe_out, "a\r\n", 3, &n, nullptr));
    ASSERT_EQ_FMT(3ul, (unsigned long)n, "%lu");
    ASSERT_RC(ZOIB_OK, input_read(buf, 2000, &count));
    ASSERT_EQ_FMT(3u, count, "%u");
    ASSERT_MEM_EQ("a\r\n", buf, 3);
    PASS();
}

TEST closed_stdin_reads_end(void)
{
    char buf[INPUT_SIZE];
    unsigned count = INPUT_SIZE + 1;
    CHECK_CALL(stdin_pipe());
    ASSERT(CloseHandle(pipe_out));
    pipe_out = nullptr;
    ASSERT_RC(ZOIB_OK, input_read(buf, 2000, &count));
    ASSERT_EQ_FMT(0u, count, "%u");
    PASS();
}

SUITE(platform)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(platform_initializes);
    RUN_TEST(stdout_write_is_complete);
    RUN_TEST(stream_clock_advances_over_delay);
}

SUITE(midi_port)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(open_rejects_missing_port);
    RUN_TEST(open_rejects_port_without_prefix);
    RUN_TEST(open_rejects_trailing_characters);
    RUN_TEST(failed_start_releases_buffers);
    RUN_TEST(short_message_is_sent);
    RUN_TEST(sysex_is_sent_once);
    RUN_TEST(partial_read_keeps_rest_queued);
    RUN_TEST(reads_end_at_buffer_boundaries);
    RUN_TEST(read_buffers_are_requeued_in_order);
    RUN_TEST(empty_buffer_times_out);
    RUN_TEST(full_queue_is_io_error);
    RUN_TEST(close_after_overflow_releases_buffers);
    RUN_TEST(requeue_failure_is_io_error);
    RUN_TEST(close_after_requeue_failure_releases_buffers);
    RUN_TEST(failed_send_is_io_error);
    RUN_TEST(send_after_ambiguous_failure_is_refused);
    RUN_TEST(close_resets_ambiguous_output);
}

SUITE(timed_stdin)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(input_read_rejects_null_buffer);
    RUN_TEST(input_read_rejects_null_count);
    RUN_TEST(empty_stdin_times_out);
    RUN_TEST(stdin_line_is_read);
    RUN_TEST(closed_stdin_reads_end);
    if (pipe_out) CloseHandle(pipe_out);
    if (pipe_in) CloseHandle(pipe_in);
}

GREATEST_MAIN_DEFS();

/* test/windows.py expects the raw bytes first and the line below last. */
int main(int argc, char **argv)
{
    platform_ready = platform_init();
    /* stdout must not translate newlines or pixel values in a Y4M pipe. */
    raw_written = fwrite("\0\n\r\x1a\xff", 1, 5, stdout);
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(platform);
    RUN_SUITE(midi_port);
    RUN_SUITE(timed_stdin);
    GREATEST_PRINT_REPORT();
    if (!greatest_all_passed()) return EXIT_FAILURE;
    puts("WinMM partial reads, timeout, I/O failures, teardown and timed stdin passed");
    return 0;
}
