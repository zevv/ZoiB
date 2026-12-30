/* UART1 observes; the graph owns MIDI recovery and output arbitration. */
#include "zoia.h"
#include "zbase_private.h"
#include "zclock.h"
#include "ztempo.h"

enum { SPP = 0xf2, TICK = 0xf8, START = 0xfa, CONTINUE = 0xfb, STOP = 0xfc };
enum { CAPACITY = 16, PULSE = ZTIME_QUARTER / 24,
       FASTEST = (PULSE << 8) / ZTEMPO_MAX, SLOWEST = (PULSE << 8) / ZTEMPO_MIN };

/* The only information shared with stock thru is this aligned owner ID.
 * No module pointer escapes the graph. */
static volatile uint32_t transmitting;

static int realtime(unsigned byte)
{
    return byte == TICK || byte == START || byte == CONTINUE || byte == STOP;
}

/* Single core, single interrupt writer. Publish the entire event before
 * advancing write. A block takes one cutoff, never chasing the writer.
 * At DIN line rate at most five bytes arrive per normal graph period. */
static volatile struct {
    unsigned event[CAPACITY];
    unsigned write, read, drops;
} input;

void zbase_clock_byte(unsigned byte)
{
    static unsigned pending, low;
    if (byte < 0xf8) {
        if (byte & 0x80) {
            pending = byte == SPP ? 2 : 0;
            return;
        }
        if (!pending)
            return;
        if (--pending) {
            low = byte;
            return;
        }
        byte = SPP | (low << 8) | (byte << 15);
    } else if (!realtime(byte)) {
        return;
    }
    unsigned w = input.write;
    if (w - input.read == CAPACITY) {
        input.drops = input.drops + 1;
        return;
    }
    input.event[w & (CAPACITY - 1)] = byte;
    input.write = w + 1;
}

#ifndef ZOIB_HOST
/* Called under the vendor ISR's interrupt mask, before the stock thru
 * decision. No parsing of unrelated messages, calls into modules or TX. */
extern "C" int hook_clock_byte(unsigned byte);
ZHOOK_ENTRY(fw_midi_thru_filter, hook_clock_byte);
int hook_clock_byte(unsigned byte)
{
    zbase_clock_byte(byte);
    return transmitting && realtime(byte) ? 0 : fw_midi_thru_filter_orig(byte);
}

/* 5.41 sends SPP thru in the foreground and stock Clock Out via the
 * short-message constructor. Filter only its final TX call; reception,
 * channel messages, SysEx and the scheduler's own TX remain untouched. */
extern "C" void hook_midi_message(unsigned n, const uint8_t *bytes)
{
    if (transmitting && ((n == 1 && realtime(bytes[0])) || (n == 3 && bytes[0] == SPP)))
        return;
    fw_midi_tx(n, bytes);
}
ZHOOK_CALL(fw_hook_midi_message, fw_midi_tx, hook_midi_message);
#endif

/* Output: one nomination per published master per block. Resolve the
 * complete preceding set, like Sync LFO, before accepting new nominations. */
static struct {
    uint32_t owner;
    unsigned id, conflict;
} claim;
enum clock_state { UNLOCATED, PLAYING, PAUSED };
static struct {
    clock_state state;
    unsigned reset, pulse;
    zoib_result result;
} output;

zoib_result zmod_clock_master(unsigned id, uint32_t owner)
{
    if (id >= ZTIME_IDS || !owner)
        return ZOIB_EINVAL;
    if (claim.owner && claim.owner != owner)
        claim.conflict = 1;
    claim.owner = owner;
    claim.id = id;
    return output.result;
}

#ifdef ZOIB_HOST
int (*zbase_clock_tx)(unsigned length, const uint8_t *bytes);
#endif

/* The vendor's 128-byte TX ring has no overflow check. Enqueue a whole
 * transition or none, leaving one byte for a subsequent emergency Stop.
 * Stock masks around its copy; protect the check and copy together. */
static int send_clock(unsigned n, const uint8_t *bytes)
{
#ifdef ZOIB_HOST
    return zbase_clock_tx && zbase_clock_tx(n, bytes);
#else
    unsigned mask;
    __asm__ volatile("cli %0;" : "=d"(mask) : : "memory");
    unsigned wr = fw_midi_tx_wr;
    unsigned capacity = n == 1 && bytes[0] == STOP ? 127 : 126;
    if (((wr - fw_midi_tx_rd) & 127) + n <= capacity)
        fw_midi_tx(n, bytes);
    int sent = fw_midi_tx_wr == ((wr + n) & 127);
    __asm__ volatile("sti %0;" : : "d"(mask) : "memory");
    return sent;
#endif
}

static int disconnect(void)
{
    const uint8_t stop = STOP;
    if (output.state == PLAYING && !send_clock(1, &stop))
        return 0;
    output.state = UNLOCATED;
    return 1;
}

void zbase_clock_release(uint32_t owner)
{
    /* Foreground, after unlink. Serialize the final Stop with graph TX. */
#ifndef ZOIB_HOST
    unsigned mask;
    __asm__ volatile("cli %0;" : "=d"(mask) : : "memory");
#endif
    if (transmitting == owner) {
        if (!disconnect())
            output.result = ZOIB_EBUSY; /* retry Stop on the next dispatch */
        transmitting = 0;
    }
#ifndef ZOIB_HOST
    __asm__ volatile("sti %0;" : : "d"(mask) : "memory");
#endif
}

static zoib_result transmit(const struct ztime_position *p)
{
    uint8_t bytes[6];
    unsigned n = 0;
    unsigned pulse = zudiv(p->quarter_tick, PULSE);
    int reset = p->reset != output.reset;
    if (output.state == PLAYING && (!p->running || reset)) {
        bytes[n++] = STOP;
        output.state = PAUSED;
    }
    if (!p->running) {
        if (reset) {
            bytes[n++] = SPP;
            bytes[n++] = 0;
            bytes[n++] = 0;
        }
    } else if (output.state != PLAYING) {
        if (!(p->quarter | p->quarter_tick)) {
            bytes[n++] = START;
            bytes[n++] = TICK;
        } else if (output.state == PAUSED) {
            /* No extra pulse on Continue. The next actual crossing is
             * the first clock of the resumed stream. */
            bytes[n++] = CONTINUE;
        } else {
            /* Mid-song acquisition: wait for an addressable sixteenth,
             * not a rounded seek followed by a burst of catch-up clocks. */
            if (p->quarter >= 4096)
                return ZOIB_ELIMIT;
            unsigned part = zudiv(pulse, 6);
            if (p->quarter_tick - part * (ZTIME_QUARTER / 4) >= p->bpm)
                return ZOIB_OK;
            unsigned spp = p->quarter * 4 + part;
            bytes[n++] = STOP;
            bytes[n++] = SPP;
            bytes[n++] = spp & 127;
            bytes[n++] = spp >> 7;
            bytes[n++] = CONTINUE;
            bytes[n++] = TICK;
        }
        output.state = PLAYING;
    } else if (pulse != output.pulse) {
        bytes[n++] = TICK;
    }
    output.pulse = pulse;
    output.reset = p->reset;
    if (n && !send_clock(n, bytes)) {
        output.state = PLAYING; /* force Stop before any resynchronization */
        return ZOIB_EBUSY;
    }
    return ZOIB_OK;
}

static zoib_result output_block(void)
{
    struct ztime_sample sample;
    enum ztime_status status = ZTIME_NONE;
    zoib_result rv = ZOIB_OK;
    uint32_t owner = claim.owner;
    if (claim.conflict)
        status = ZTIME_CONFLICT;
    else if (owner)
        rv = zmod_time_read(claim.id, &status, &sample);
    claim.owner = claim.conflict = 0;
    if (rv != ZOIB_OK || status != ZTIME_MATCH || owner != sample.owner)
        owner = 0;
    if (owner != transmitting || output.result == ZOIB_EBUSY) {
        if (!disconnect())
            return ZOIB_EBUSY;
        transmitting = owner;
        if (owner)
            output.reset = sample.position.reset;
    }
    if (status == ZTIME_CONFLICT)
        return ZOIB_ECONFLICT;
    return owner ? transmit(&sample.position) : rv;
}

/* Input: one recovered playhead, independent of output ownership. */
struct midi_clock {
    struct zclock_sample position;
    struct zclock_period history;
    unsigned elapsed, period, rate, step, fraction; /* elapsed in blocks; others Q8 */
    int debt; /* distance from playhead to last pulse anchor, in ZTIME ticks */
    unsigned pending, seen, doubled, drops, invalid, exhausted;
};
static struct midi_clock port;

/* Recognize an isolated missing pulse only after lock. Two consecutive
 * double intervals are a rate change, not an endless train of losses. */
static unsigned measure(struct midi_clock *m)
{
    unsigned dt = m->elapsed, pulses = 1;
    unsigned doubled = m->history.count >= 4 && (dt << 8) * 3 > m->period * 5 &&
                       (dt << 8) * 2 < m->period * 5;
    if (doubled && m->doubled) {
        /* The preceding anchor already counted both pulses. */
        pulses = 0;
        zclock_period_clear(&m->history);
    } else if (doubled) {
        pulses = 2;
        zclock_period_add(&m->history, dt >> 1);
        dt = (dt + 1) >> 1;
    }
    m->doubled = pulses == 2;
    unsigned period = zclock_period_add(&m->history, dt);
    /* Use the same tempo limits as the internal clock. */
    m->period = period < FASTEST ? (unsigned)FASTEST : period > SLOWEST ? (unsigned)SLOWEST : period;
    m->rate = zudiv((PULSE << 16) + (m->period >> 1), m->period);
    m->position.bpm = (m->rate + 128) >> 8;
    return pulses;
}

static void pulse(struct midi_clock *m)
{
    struct zclock_sample *p = &m->position;
    unsigned pulses = 1;
    if (!m->seen) {
        /* Allow the full range on reacquisition, even if the old song
         * was much faster. Only resume extrapolates from its old rate. */
        m->period = 0;
        if (m->pending != CONTINUE)
            m->rate = p->bpm = 0;
    }
    if (m->seen && m->elapsed)
        pulses = measure(m);
    m->seen = 1;
    m->elapsed = 0;
    if (m->pending) {
        if (m->pending == START) {
            p->tick = p->quarter = 0;
            ++p->epoch;
            m->exhausted = 0;
        }
        m->pending = m->doubled = 0;
        m->invalid = 0;
        p->running = 1;
        m->debt = 0;
        m->fraction = 0;
        m->step = m->rate;
    } else if (p->running) {
        /* Close roughly half the phase error over the next interval.
         * Never rewind, jump to an anchor or cross two trigger boundaries
         * in two blocks (the shortest grid is 45000/64 ticks). */
        int debt = m->debt + (int)(pulses * PULSE);
        /* Keep the anchor through large tempo changes, but limit the
         * correction separately. Bound debt even for malformed streams. */
        int limit = ZTIME_QUARTER;
        m->debt = debt < -limit ? -limit : debt > limit ? limit : debt;
        int error = m->debt - (int)(m->rate >> 8);
        error = error < -4096 ? -4096 : error > 4096 ? 4096 : error;
        unsigned step = (unsigned)((int)m->rate + error * (int)m->rate / 4096);
        m->step = step > (ZTIME_MAX_STEP << 8) ? ZTIME_MAX_STEP << 8 : step;
    }
}

static void event(struct midi_clock *m, unsigned e)
{
    struct zclock_sample *p = &m->position;
    switch (e & 255) {
    case START:
        m->pending = START;
        break;
    case CONTINUE:
        if (!p->running)
            m->pending = CONTINUE;
        break;
    case STOP:
        m->pending = p->running = 0;
        break;
    case SPP:
        if (!p->running && m->pending != START) {
            unsigned sixteenths = e >> 8;
            p->quarter = sixteenths >> 2;
            p->tick = (sixteenths & 3) * (ZTIME_QUARTER / 4);
            ++p->epoch;
            m->exhausted = 0;
        }
        break;
    case TICK:
        pulse(m);
        break;
    }
}

void zbase_clock_block(void)
{
    output.result = output_block();
    struct midi_clock *m = &port;
    struct zclock_sample *p = &m->position;
    unsigned end = input.write, drops = input.drops;
    if (m->drops != drops) {
        /* Never guess which command was lost. Require a fresh start or
         * continue and expose the fault to readers until then. */
        input.read = end;
        m->drops = drops;
        m->invalid = 1;
        m->pending = p->running = m->seen = m->doubled = 0;
        zclock_period_clear(&m->history);
        return;
    }
    unsigned epoch = p->epoch, running = p->running;
    if (m->seen)
        ++m->elapsed;
    for (unsigned r = input.read; r != end; ++r) {
        unsigned e = input.event[r & (CAPACITY - 1)];
        input.read = r + 1;
        if (e == STOP)
            running = 0; /* even Stop + Continue + clock in one block holds */
        event(m, e);
    }
    if (m->seen && (m->elapsed << 8) >= 3 * (m->period ? m->period : (unsigned)SLOWEST)) {
        if (p->running && !m->pending)
            m->pending = CONTINUE;
        p->running = m->seen = m->doubled = 0;
        zclock_period_clear(&m->history);
    }
    if (running && p->running && p->epoch == epoch && !m->exhausted) {
        unsigned amount = m->step + m->fraction;
        m->fraction = amount & 255;
        p->tick += amount >> 8;
        m->debt -= (int)(amount >> 8);
        if (p->tick >= ZTIME_QUARTER) {
            p->tick -= ZTIME_QUARTER;
            if (++p->quarter == 0)
                m->exhausted = 1;
        }
    }
}

zoib_result zmod_clock_read(struct zclock_sample *out)
{
    if (!out)
        return ZOIB_EINVAL;
    if (port.invalid || port.exhausted)
        return ZOIB_EIO;
    *out = port.position;
    return ZOIB_OK;
}
