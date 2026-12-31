/* Shipped modules on the native host (libzhost), one suite per module,
 * each with at least one stated property. Add a suite here for a new
 * module; module.h has the block loop. Conv and NAM are pedal-only:
 * conv.cc tests the Conv engine, NAM has no host build. */
#include <inttypes.h>
#include <string.h>
#include "test.h"
#include "module.h"

/* FIDs and jacks, as in the module sources. */
enum class Module { Repitch = 2, Transport = 3, SyncLfo = 4, Iq = 15, SyncGate = 16 };
enum class RepitchJack { In, Shift, Out };
enum class TransportJack { Tempo, Run, Reset, Running, Start, Stop, ResetOut };
enum class SyncLfoJack { Out };
enum class IqJack { In, I, Q };

static zinst_t *pitch, *transport, *lfo, *gate;

static void setup(void *udata)
{
    (void)udata;
    pitch = transport = lfo = gate = nullptr;
}

static void teardown(void *udata)
{
    (void)udata;
    zhost_destroy(pitch);
    zhost_destroy(transport);
    zhost_destroy(lfo);
    zhost_destroy(gate);
}

/* Repitch: one second of input, measured over its last half. */

constexpr int AMPLITUDE = 1 << 30;
static int32_t in[SECOND], out[SECOND];

static enum greatest_test_res shift(int32_t cv)
{
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::Repitch, nullptr, 0, &pitch));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(pitch, (int)RepitchJack::Shift, cv));
    CHECK_CALL(process(pitch, SECOND, {{ (int)RepitchJack::In, in }}, {{ (int)RepitchJack::Out, out }}));
    PASS();
}

/* Rising zero crossings in the last half second. */
static unsigned crossings(const int32_t *x)
{
    unsigned k = 0;
    for (int n = SECOND / 2; n < SECOND; ++n) k += x[n - 1] < 0 && x[n] >= 0;
    return k;
}

/* Within the input level, plus the overshoot of the interpolation filter. */
static enum greatest_test_res bounded(void)
{
    for (int n = 0; n < SECOND; ++n) ASSERT_IN_RANGE(0, out[n], AMPLITUDE + AMPLITUDE / 64);
    PASS();
}

TEST repitch_keeps_silence(void)
{
    memset(in, 0, sizeof in);
    CHECK_CALL(shift(0));
    for (int n = 0; n < SECOND; ++n) ASSERT_EQ_FMT(0, out[n], "%" PRId32);
    PASS();
}

/* The center of the shift control is unity. */
TEST repitch_at_center_keeps_the_pitch(void)
{
    sine(in, SECOND, 441, AMPLITUDE);
    CHECK_CALL(shift(0));
    CHECK_CALL(bounded());
    ASSERT_IN_RANGE(crossings(in), crossings(out), 1);
    PASS();
}

/* 0.1 above the center is one octave up. */
TEST repitch_octave_up_doubles_the_frequency(void)
{
    sine(in, SECOND, 441, AMPLITUDE);
    CHECK_CALL(shift(0x0ccccccd));
    CHECK_CALL(bounded());
    ASSERT_IN_RANGE(2 * crossings(in), crossings(out), 4);
    PASS();
}

/* Transport and Sync LFO: blocks run in the order of the pedal, the
 * shared time first. Sync LFO reads the position that Transport publishes. */

static enum greatest_test_res run(unsigned blocks, int32_t *cv)
{
    for (unsigned b = 0; b < blocks; ++b) {
        ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
        if (transport) ASSERT_RC(ZOIB_OK, zhost_process(transport));
        ASSERT_RC(ZOIB_OK, zhost_process(lfo));
        ASSERT_RC(ZOIB_OK, zhost_read_cv(lfo, (int)SyncLfoJack::Out, &cv[b]));
        ASSERT(cv[b] >= 0);
    }
    PASS();
}

static enum greatest_test_res create_timeline(void)
{
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::Transport, nullptr, 0, &transport));
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::SyncLfo, nullptr, 0, &lfo));
    PASS();
}

TEST sync_lfo_without_transport_is_zero(void)
{
    int32_t cv[100];
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::SyncLfo, nullptr, 0, &lfo));
    CHECK_CALL(run(100, cv));
    for (unsigned b = 0; b < 100; ++b) ASSERT_EQ_FMT(0, cv[b], "%" PRId32);
    PASS();
}

/* Default 66 BPM: a quarter note lasts 750 * 60 / 66 = 681.8 blocks. The
 * default saw rises through each quarter and falls once at its end. */
TEST saw_wraps_once_per_quarter_at_the_tempo(void)
{
    static int32_t cv[3 * BLOCKS_PER_SECOND];
    unsigned wraps[4], nwrap = 0;
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(3 * BLOCKS_PER_SECOND, cv));
    for (unsigned b = 1; b < 3 * BLOCKS_PER_SECOND; ++b) {
        if (cv[b] >= cv[b - 1]) continue;
        ASSERT(nwrap < 4);
        wraps[nwrap++] = b;
    }
    ASSERT_EQ(3u, nwrap);
    ASSERT_IN_RANGE(682, wraps[1] - wraps[0], 1);
    ASSERT_IN_RANGE(682, wraps[2] - wraps[1], 1);
    PASS();
}

TEST stopped_transport_holds_the_wave(void)
{
    int32_t cv[100];
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(100, cv));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 0));
    CHECK_CALL(run(100, cv));
    for (unsigned b = 2; b < 100; ++b) ASSERT_EQ_FMT(cv[1], cv[b], "%" PRId32);
    ASSERT(cv[1] > 0);
    PASS();
}

TEST reset_returns_the_wave_to_zero(void)
{
    int32_t cv[300];
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(300, cv));
    ASSERT(cv[299] > 0x10000000);
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, (int)TransportJack::Reset, 0x7fffffff));
    CHECK_CALL(run(3, cv));
    ASSERT_LT(cv[2], cv[0]);
    ASSERT_LT(cv[2], 0x01000000);
    PASS();
}

/* Sync Gate. Run the readers on opposite sides of the Transport callback.
 * Check all three outputs on every block, including pulse width. */
enum class TestNote { Quarter, Bar, Whole, Half, Eighth, Sixteenth, ThirtySecond, Immediate };
constexpr int HIGH = 0x40000000, ON = 1, BEGIN_GATE = 3, END_GATE = 4;

static greatest_test_res blocks(unsigned n, int32_t request, unsigned expected, bool pulse = false)
{
    ASSERT_RC(ZOIB_OK, zhost_write_cv(gate, 0, request));
    while (n--) {
        ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
        ASSERT_RC(ZOIB_OK, zhost_process(gate));
        if (transport) ASSERT_RC(ZOIB_OK, zhost_process(transport));
        ASSERT_RC(ZOIB_OK, zhost_process(lfo));
        int32_t cv;
        ASSERT_RC(ZOIB_OK, zhost_read_cv(lfo, 0, &cv));
        ASSERT_EQ(pulse ? INT32_MAX : 0, cv);
        for (int j = 0; j < 3; ++j) {
            ASSERT_RC(ZOIB_OK, zhost_read_cv(gate, j + 1, &cv));
            ASSERT_EQ((expected & (1u << j)) ? INT32_MAX : 0, cv);
        }
    }
    PASS();
}

/* 300 BPM: 150 blocks per quarter. Prime through position zero. */
static greatest_test_res timeline(TestNote grid, TestNote duration, int count_index, bool seven = false)
{
    int meter[] = {seven ? 6 : 3, seven ? 2 : 1, 5, 0, 1}; /* CV clock, outputs on */
    int wave[] = {(int)(grid == TestNote::Immediate ? TestNote::Quarter : grid), 0, 0, 3, 5};
    int opts[] = {5, (int)grid, (int)duration, count_index};
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::Transport, meter, 5, &transport));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Tempo, 65535));
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::SyncLfo, wave, 5, &lfo));
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::SyncGate, opts, 4, &gate));
    CHECK_CALL(blocks(2, 0, 0));
    PASS();
}

/* Transport outputs describe the same block as both readers. */
enum { RUNNING = 1, START_PULSE = 2, STOP_PULSE = 4, RESET_PULSE = 8 };

static greatest_test_res outputs(unsigned expected)
{
    for (int j = (int)TransportJack::Running; j <= (int)TransportJack::ResetOut; ++j) {
        int32_t cv;
        ASSERT_RC(ZOIB_OK, zhost_read_cv(transport, j, &cv));
        ASSERT_EQ((expected & 1) ? INT32_MAX : 0, cv);
        expected >>= 1;
    }
    PASS();
}

TEST lifecycle_tracks_both_readers(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Quarter, 1));
    CHECK_CALL(outputs(RUNNING)); /* first match, no synthetic start */
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 0));
    CHECK_CALL(blocks(1, HIGH, 0));
    CHECK_CALL(outputs(RUNNING));
    CHECK_CALL(blocks(1, 0, 0));
    CHECK_CALL(outputs(STOP_PULSE));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 65535));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, (int)TransportJack::Reset, HIGH));
    CHECK_CALL(blocks(1, 0, 0));
    CHECK_CALL(outputs(0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, true));
    CHECK_CALL(outputs(RUNNING | START_PULSE | RESET_PULSE));
    CHECK_CALL(blocks(1, 0, ON));
    CHECK_CALL(outputs(RUNNING));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 0));
    CHECK_CALL(blocks(1, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE));
    CHECK_CALL(outputs(STOP_PULSE));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 65535));
    CHECK_CALL(blocks(2, 0, 0)); /* resume away from zero, no SL pulse */
    CHECK_CALL(outputs(RUNNING | START_PULSE));
    PASS();
}

TEST conflict_silences_outputs_without_stop_or_restart(void)
{
    int32_t cv[2];
    int opts[] = {-1, -1, -1, -1, 1};
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::Transport, opts, 5, &transport));
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::SyncLfo, nullptr, 0, &lfo));
    CHECK_CALL(run(2, cv));
    CHECK_CALL(outputs(RUNNING));
    zinst_t *other;
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::Transport, opts, 5, &other));
    ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
    ASSERT_RC(ZOIB_OK, zhost_process(other));
    int32_t level;
    ASSERT_RC(ZOIB_OK, zhost_read_cv(other, (int)TransportJack::Running, &level));
    ASSERT_EQ(0, level); /* the previous publication belongs to transport */
    ASSERT_RC(ZOIB_OK, zhost_process(transport));
    CHECK_CALL(run(1, cv));
    CHECK_CALL(outputs(0));
    zhost_destroy(other);
    CHECK_CALL(run(1, cv));
    CHECK_CALL(outputs(RUNNING));
    PASS();
}

TEST transport_defaults_to_three_cells(void)
{
    CHECK_CALL(create_timeline());
    for (int j = 0; j <= (int)TransportJack::ResetOut; ++j) {
        int present;
        ASSERT_RC(ZOIB_OK, zhost_has_jack(transport, j, &present));
        ASSERT_EQ(j < (int)TransportJack::Running, present);
    }
    int32_t cv[3];
    CHECK_CALL(run(3, cv));
    ASSERT(cv[2] > 0);
    PASS();
}

TEST gate_tracks_lfo(TestNote note, unsigned ticks)
{
    CHECK_CALL(timeline(note, note, 1, true));
    /* Four successive boundaries, including fractional-block periods. */
    for (unsigned i = 0; i < 2; ++i) {
        unsigned before = (2 * i * ticks + 299) / 300;
        unsigned start = ((2 * i + 1) * ticks + 299) / 300;
        unsigned end = ((2 * i + 2) * ticks + 299) / 300;
        CHECK_CALL(blocks(start - before - 1, 0, 0));
        CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, true));
        CHECK_CALL(blocks(end - start - 1, 0, ON));
        CHECK_CALL(blocks(1, 0, END_GATE, true));
    }
    PASS();
}

TEST level_samples_only_at_boundaries(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Quarter, 0));
    CHECK_CALL(blocks(148, HIGH, 0));
    CHECK_CALL(blocks(1, 0, 0));
    CHECK_CALL(blocks(1, HIGH - 1, 0, true));
    CHECK_CALL(blocks(149, HIGH, 0)); /* one block late */
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, true));
    CHECK_CALL(blocks(149, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE, true));
    PASS();
}

TEST second_edge_on_boundary_still_starts_gate(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Eighth, 1));
    CHECK_CALL(blocks(1, HIGH, 0));
    CHECK_CALL(blocks(148, 0, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, true));
    CHECK_CALL(blocks(74, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE));
    PASS();
}

TEST repeated_requests_neither_cancel_nor_retrigger(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Eighth, 1));
    CHECK_CALL(blocks(1, HIGH, 0));
    CHECK_CALL(blocks(73, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0));
    CHECK_CALL(blocks(74, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, true));
    CHECK_CALL(blocks(74, HIGH, ON));
    CHECK_CALL(blocks(1, HIGH, END_GATE));
    CHECK_CALL(blocks(74, HIGH, 0));
    CHECK_CALL(blocks(1, HIGH, 0, true));
    PASS();
}

TEST bar_from_beat_four_lasts_four_quarters(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Bar, 1));
    for (int beat = 1; beat <= 7; ++beat) {
        CHECK_CALL(blocks(149, 0, beat > 3 ? ON : 0));
        unsigned expected = beat < 3 ? 0 : beat == 3 ? BEGIN_GATE : beat == 7 ? END_GATE : ON;
        CHECK_CALL(blocks(1, beat == 3 ? HIGH : 0, expected, true));
    }
    PASS();
}

TEST bar_gate_follows_meter_change(void)
{
    CHECK_CALL(timeline(TestNote::Bar, TestNote::Bar, 2));
    CHECK_CALL(blocks(599, 0, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, true));
    transport->opt[0] = 6;
    transport->opt[1] = 2;
    CHECK_CALL(blocks(599, 0, ON));
    CHECK_CALL(blocks(1, 0, ON, true)); /* first 7/8 downbeat */
    CHECK_CALL(blocks(524, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE, true));
    PASS();
}

TEST immediate_gate_uses_position_not_block_count(void)
{
    CHECK_CALL(timeline(TestNote::Immediate, TestNote::Eighth, 1));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE));
    CHECK_CALL(blocks(24, 0, ON));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Tempo, 0));
    /* One published 300 BPM step remains, then 50 * 300 ticks at 20 BPM. */
    CHECK_CALL(blocks(750, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE));
    PASS();
}

TEST stop_ends_the_gate(void)
{
    CHECK_CALL(timeline(TestNote::Immediate, TestNote::Quarter, 1));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 0));
    CHECK_CALL(blocks(1, HIGH, ON));
    CHECK_CALL(blocks(1, HIGH, END_GATE));
    CHECK_CALL(blocks(1, HIGH, 0));
    PASS();
}

/* Start at zero, so that the elapsed position cannot reach the length. */
TEST reset_ends_the_gate(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Quarter, 1));
    CHECK_CALL(blocks(1, HIGH, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, (int)TransportJack::Reset, HIGH));
    CHECK_CALL(blocks(1, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, true));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, (int)TransportJack::Reset, 0));
    CHECK_CALL(blocks(10, 0, ON));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, (int)TransportJack::Reset, HIGH));
    CHECK_CALL(blocks(1, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE, true));
    CHECK_CALL(blocks(1, 0, 0));
    PASS();
}

TEST lost_time_ends_the_gate(void)
{
    CHECK_CALL(timeline(TestNote::Immediate, TestNote::Quarter, 1));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE));
    zhost_destroy(transport);
    transport = nullptr;
    CHECK_CALL(blocks(1, HIGH, END_GATE));
    CHECK_CALL(blocks(1, HIGH, 0));
    PASS();
}

/* A block that the gate misses is no event; the end follows the position. */
TEST skipped_block_keeps_the_gate(void)
{
    CHECK_CALL(timeline(TestNote::Immediate, TestNote::Eighth, 1));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE));
    ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
    ASSERT_RC(ZOIB_OK, zhost_process(transport));
    ASSERT_RC(ZOIB_OK, zhost_process(lfo));
    CHECK_CALL(blocks(73, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE));
    PASS();
}

TEST option_edit_discards_armed_request(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Eighth, 1));
    CHECK_CALL(blocks(1, HIGH, 0));
    gate->opt[3] = 2;
    CHECK_CALL(blocks(148, 0, 0));
    CHECK_CALL(blocks(1, 0, 0, true));
    PASS();
}

TEST reset_starts_armed_request_at_zero(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Eighth, 1));
    CHECK_CALL(blocks(10, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, (int)TransportJack::Reset, HIGH));
    CHECK_CALL(blocks(1, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, true));
    CHECK_CALL(outputs(RUNNING | RESET_PULSE));
    CHECK_CALL(blocks(74, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE));
    PASS();
}

/* Arm while stopped, reset, then start: the gate starts at zero. */
TEST armed_request_waits_for_the_start(void)
{
    CHECK_CALL(timeline(TestNote::Quarter, TestNote::Eighth, 1));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 0));
    CHECK_CALL(blocks(2, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, (int)TransportJack::Reset, HIGH));
    CHECK_CALL(blocks(2, 0, 0));
    CHECK_CALL(outputs(RESET_PULSE));
    CHECK_CALL(blocks(198, 0, 0));
    CHECK_CALL(outputs(0));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, (int)TransportJack::Run, 65535));
    CHECK_CALL(blocks(1, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, true));
    CHECK_CALL(blocks(74, 0, ON));
    CHECK_CALL(blocks(1, 0, END_GATE));
    PASS();
}

/* IQ: impulse responses at full scale and 60 dB down, and the spectra of
 * the full-scale one. The impulse sits on the last sample of a block: Q
 * must carry it across. Each is computed once and only read by the tests. */

constexpr int IMPULSE = 32768, START = ZOIA_BLOCK - 1, FREQS = 400;
static const int32_t levels[2] = { INT32_MIN, 1 << 21 };
static const char *const level_names[2] = { "full", "minus60db" };
static int32_t i[2][IMPULSE], q[2][IMPULSE];
static enum greatest_test_res responses[2];
static int computed[2];
struct phasor {
    double re, im;
};
static phasor a[FREQS], b[FREQS];
static unsigned freqs;

static enum greatest_test_res impulse(unsigned k)
{
    static int32_t x[IMPULSE];
    zinst_t *iq;
    memset(x, 0, sizeof x);
    x[START] = levels[k];
    ASSERT_RC(ZOIB_OK, zhost_create((int)Module::Iq, nullptr, 0, &iq));
    enum greatest_test_res res = process(iq, IMPULSE, {{ (int)IqJack::In, x }},
                                         {{ (int)IqJack::I, i[k] }, { (int)IqJack::Q, q[k] }});
    zhost_destroy(iq);
    return res;
}

static enum greatest_test_res response(unsigned k)
{
    if (!computed[k]) {
        computed[k] = 1;
        responses[k] = impulse(k);
    }
    return responses[k];
}

static void transform(double hz)
{
    double w = 2 * acos(-1.) * hz / (double)RATE;
    double sr = cos(w), si = -sin(w);
    phasor x = {0, 0}, y = {0, 0};
    for (int n = IMPULSE - 1; n >= START; --n) {
        x = {x.re * sr - x.im * si + (double)i[0][n], x.re * si + x.im * sr};
        y = {y.re * sr - y.im * si + (double)q[0][n], y.re * si + y.im * sr};
    }
    a[freqs] = x;
    b[freqs++] = y;
}

static enum greatest_test_res spectrum(void)
{
    CHECK_CALL(response(0));
    if (!freqs) {
        for (double hz = 20; hz < 20000; hz *= 1.02) transform(hz);
        transform(20000);
    }
    PASS();
}

TEST iq_is_silent_outside_the_impulse(unsigned k)
{
    CHECK_CALL(response(k));
    for (int n = 0; n < IMPULSE; ++n)
        if (n < START || n >= IMPULSE - ZOIA_BLOCK) {
            ASSERT_EQ_FMT(0, i[k][n], "%" PRId32);
            ASSERT_EQ_FMT(0, q[k][n], "%" PRId32);
        }
    PASS();
}

TEST iq_alternate_samples_are_zero(unsigned k)
{
    CHECK_CALL(response(k));
    for (int n = 0; n < IMPULSE; ++n)
        ASSERT_EQ_FMT(0, (n & 1) ? q[k][n] : i[k][n], "%" PRId32);
    PASS();
}

/* Opposite polarity, 60 dB down: no gain normalization or gating. */
TEST iq_quiet_opposite_impulse_scales_linearly(void)
{
    CHECK_CALL(response(0));
    CHECK_CALL(response(1));
    ASSERT_IN_RANGE(-i[0][START] / 1024., i[1][START], 64);
    ASSERT_IN_RANGE(-q[0][START + 1] / 1024., q[1][START + 1], 64);
    PASS();
}

TEST iq_i_and_q_have_unity_gain(void)
{
    CHECK_CALL(spectrum());
    for (unsigned f = 0; f < freqs; ++f) {
        ASSERT_IN_RANGE(1, hypot(a[f].re, a[f].im) / 0x1p31, 0.000003);
        ASSERT_IN_RANGE(1, hypot(b[f].re, b[f].im) / 0x1p31, 0.000003);
    }
    PASS();
}

/* The unwanted sideband must be at least 78 dB below the wanted one. */
TEST iq_unwanted_sideband_is_78db_down(void)
{
    CHECK_CALL(spectrum());
    // a - jb and a + jb.
    for (unsigned f = 0; f < freqs; ++f)
        ASSERT_LT(hypot(a[f].re + b[f].im, a[f].im - b[f].re),
                  0.0001259 * hypot(a[f].re - b[f].im, a[f].im + b[f].re));
    PASS();
}

SUITE(repitch)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(repitch_keeps_silence);
    RUN_TEST(repitch_at_center_keeps_the_pitch);
    RUN_TEST(repitch_octave_up_doubles_the_frequency);
}

SUITE(transport_outputs)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(lifecycle_tracks_both_readers);
    RUN_TEST(conflict_silences_outputs_without_stop_or_restart);
    RUN_TEST(transport_defaults_to_three_cells);
}

SUITE(sync_lfo)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TEST(sync_lfo_without_transport_is_zero);
    RUN_TEST(saw_wraps_once_per_quarter_at_the_tempo);
    RUN_TEST(stopped_transport_holds_the_wave);
    RUN_TEST(reset_returns_the_wave_to_zero);
}

SUITE(sync_gate)
{
    SET_SETUP(setup, nullptr);
    SET_TEARDOWN(teardown, nullptr);
    RUN_TESTp(gate_tracks_lfo, TestNote::Quarter, 45000);
    RUN_TESTp(gate_tracks_lfo, TestNote::Bar, 157500);
    RUN_TESTp(gate_tracks_lfo, TestNote::Whole, 180000);
    RUN_TESTp(gate_tracks_lfo, TestNote::Half, 90000);
    RUN_TESTp(gate_tracks_lfo, TestNote::Eighth, 22500);
    RUN_TESTp(gate_tracks_lfo, TestNote::Sixteenth, 11250);
    RUN_TESTp(gate_tracks_lfo, TestNote::ThirtySecond, 5625);
    RUN_TEST(level_samples_only_at_boundaries);
    RUN_TEST(second_edge_on_boundary_still_starts_gate);
    RUN_TEST(repeated_requests_neither_cancel_nor_retrigger);
    RUN_TEST(bar_from_beat_four_lasts_four_quarters);
    RUN_TEST(bar_gate_follows_meter_change);
    RUN_TEST(immediate_gate_uses_position_not_block_count);
    RUN_TEST(stop_ends_the_gate);
    RUN_TEST(reset_ends_the_gate);
    RUN_TEST(lost_time_ends_the_gate);
    RUN_TEST(skipped_block_keeps_the_gate);
    RUN_TEST(option_edit_discards_armed_request);
    RUN_TEST(reset_starts_armed_request_at_zero);
    RUN_TEST(armed_request_waits_for_the_start);
}

SUITE(iq)
{
    for (unsigned k = 0; k < 2; ++k) {
        greatest_set_test_suffix(level_names[k]);
        RUN_TESTp(iq_is_silent_outside_the_impulse, k);
        greatest_set_test_suffix(level_names[k]);
        RUN_TESTp(iq_alternate_samples_are_zero, k);
    }
    RUN_TEST(iq_quiet_opposite_impulse_scales_linearly);
    RUN_TEST(iq_i_and_q_have_unity_gain);
    RUN_TEST(iq_unwanted_sideband_is_78db_down);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(repitch);
    RUN_SUITE(transport_outputs);
    RUN_SUITE(sync_lfo);
    RUN_SUITE(sync_gate);
    RUN_SUITE(iq);
    GREATEST_MAIN_END();
}
