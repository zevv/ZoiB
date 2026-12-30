/* Module-facing helpers. No runtime imports beyond the normal module bindings. */
#ifndef ZMOD_IO_H
#define ZMOD_IO_H

#include "zmod.h"
#include "zfix.h"

#ifdef ZOIB_HOST
#include "zhost_mod.h"
#else
#define ZOIB_FWSYMS_MODULE_ONLY
extern "C" {
#include "fwsyms.h"
}
#undef ZOIB_FWSYMS_MODULE_ONLY
#ifndef ZOIB_FWSYMS_MODULE_H
#error "Regenerate fwsyms.h with build/syms.py for module IO"
#endif
#endif

/* Index by declaration, not by visible key. The proxy checks the declared
 * roles before process. Only access a jack enabled by the current options. */
static inline const int32_t *zmod_audio_in(const zinst_t *inst, int index)
{
    return zmod_jack_at(inst, index)->buf;
}

static inline int32_t *zmod_audio_out(zinst_t *inst, int index)
{
    return zmod_jack_at(inst, index)->buf;
}

/* Raw incoming CV excludes the knob. Both CV and audio are signed Q1.31. */
static inline int32_t zmod_cv_in(const zinst_t *inst, int index)
{
    return zmod_jack_at(inst, index)->cv;
}

static inline void zmod_cv_out(zinst_t *inst, int index, int32_t value)
{
    zmod_jack_at(inst, index)->cv = value;
}

/* Effective input: unsigned knob / 65536 plus CV. Preserve negative values;
 * the module decides whether its physical quantity is unipolar. */
static inline int32_t zmod_control(const zinst_t *inst, int index)
{
    const zjack_t *jack = zmod_jack_at(inst, index);
    return zf_add((int32_t)jack->knob << 15, jack->cv);
}

/* Once in init. The instance owns the zeroed allocation, including on cancel. */
static inline void *zmod_alloc_state(zinst_t *inst, int kind, unsigned size)
{
    inst->state = fw_alloc(kind, size);
    return inst->state;
}

/* One turn is 65536 steps. No interpolation. */
static inline int32_t zmod_sine(uint16_t phase)
{
#ifdef ZOIB_HOST
    return zhost_sine_sample(phase);
#else
    return fw_sine_table[phase];
#endif
}

static inline int zmod_shift_down(void)
{
#ifdef ZOIB_HOST
    return 0; /* The native harness has no physical panel. */
#else
    return fw_button_down(0x2b);
#endif
}

#endif
