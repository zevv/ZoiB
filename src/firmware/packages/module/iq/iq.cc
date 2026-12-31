/* Quadrature pair, 48 kHz. Q lags I by 90 degrees; neither is dry. */
#include "zmod_io.h"

namespace {
enum class Jack { Input, OutI, OutQ };
}

constexpr int STAGES = 7, HEADROOM = 3;

/* A(c) = (z^-2 - c)/(1 - c z^-2). Q has one extra sample of delay.
 * Minimax fit of arg(Q/I) on 20..12000 Hz (mirrored about 12 kHz):
 * solve for 15 alternating equal phase errors, stationary except at 20 Hz.
 * Q31, largest c first: peak prefix impulse L1 < 7.2, difference < 5.5.
 * Three guard bits keep both in range even for full-scale input. */
static const zq31_t coeff_i[STAGES] = {
    2138134478, 2115682379, 2058993171, 1912099242, 1559573790, 880057663, 131614453
};
static const zq31_t coeff_q[STAGES] = {
    2144612484, 2129248495, 2094027474, 2002410490, 1771188173, 1260996721, 467410103
};

struct history {
    int32_t x, y;
    uint32_t remainder;
};

struct iq_state {
    struct history i[STAGES][2], q[STAGES][2];
    int32_t delay;
};

static void iq_init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(struct iq_state));
}

/* y[n] = x[n-2] + c * (y[n-2] - x[n]). Run even and odd samples
 * separately. Carry discarded product bits into the next update of that
 * same recurrence: no DC bias or stuck low-level tails at near-unit poles. */
static void cascade(int32_t *buf, struct history state[][2], const zq31_t *coeff)
{
    for (int k = 0; k < STAGES; ++k) {
        zq31_t c = coeff[k];
        for (int p = 0; p < 2; ++p) {
            struct history h = state[k][p];
            for (int n = p; n < ZOIA_BLOCK; n += 2) {
                int32_t x = buf[n];
                int32_t d = h.y - x;
#ifdef ZOIB_HOST
                int32_t hi = (int32_t)(((int64_t)c * d) >> 31);
#else
                /* Positive c rules out the saturating -1 * -1 high partial. */
                int32_t hi = __builtin_bfin_mult_fr1x32x32(c, d);
#endif
                uint32_t lo = ((uint32_t)c * (uint32_t)d) & 0x7fffffffu;
                uint32_t sum = lo + h.remainder;
                h.remainder = sum & 0x7fffffffu;
                h.y = h.x + hi + (int32_t)(sum >> 31);
                h.x = x;
                buf[n] = h.y;
            }
            state[k][p] = h;
        }
    }
}

static void iq_process(zinst_t *inst)
{
    struct iq_state *s = (iq_state *)inst->state;
    const int32_t *in = zmod_audio_in(inst, (int)Jack::Input);
    int32_t *i = zmod_audio_out(inst, (int)Jack::OutI);
    int32_t *q = zmod_audio_out(inst, (int)Jack::OutQ);
    if (!s) {
        for (int n = 0; n < ZOIA_BLOCK; ++n) i[n] = q[n] = 0;
        return;
    }

    int32_t prev = s->delay;
    for (int n = 0; n < ZOIA_BLOCK; ++n) {
        int32_t x = in[n] >> HEADROOM;
        i[n] = x;
        q[n] = prev;
        prev = x;
    }
    s->delay = prev;
    cascade(i, s->i, coeff_i);
    cascade(q, s->q, coeff_q);
    for (int n = 0; n < ZOIA_BLOCK; ++n) {
        i[n] = zf_shl(i[n], HEADROOM);
        q[n] = zf_shl(q[n], HEADROOM);
    }
}

static constexpr zmod_jackdef iq_jacks[] = {
    [(int)Jack::Input] = ZMOD_AUDIO_IN(.name = "in", .help = ""),
    [(int)Jack::OutI] = ZMOD_AUDIO_OUT(.name = "I", .help = ""),
    [(int)Jack::OutQ] = ZMOD_AUDIO_OUT(.name = "Q", .help = ""),
};

static constexpr zmod_spec iq = {
    .fid = Fid::Iq,
    .quality = Quality::Bad,
    .name = "I/Q",
    .category = ModuleCategory::Audio,
    .help = "Quadrature splitter, one signal on, 90° phase different Q/I signals out.\n",
    .options = {},
    .jacks = iq_jacks,
    .metrics = {},
    .callbacks = { .init = iq_init, .process = iq_process },
};

ZMOD_REGISTER(iq);
