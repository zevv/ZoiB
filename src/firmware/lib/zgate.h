/* Digital controls on ordinary CV inputs. Keep the saved knob and cable ABI. */
#ifndef ZGATE_H
#define ZGATE_H

#include "zmod_io.h"

static inline int zgate_high(const zinst_t *inst, int index)
{
    return zmod_control(inst, index) >= 0x40000000;
}

/* The panel formatter receives unsigned Q0.32, not signed DSP Q1.31. */
static inline int zgate_display_high(int32_t value)
{
    return (uint32_t)value >= 0x80000000u;
}

static inline int zgate_toggle_turn(zjack_t *jack, int detents, int push)
{
    if (detents)
        jack->knob = detents > 0 ? 65535 : 0;
    else if (push)
        jack->knob = jack->knob < 32768 ? 65535 : 0;
    return 1;
}

/* One foreground writer, one DSP reader. A short press survives release
 * before the next block. Neither the saved knob nor the CV latch is a
 * mailbox. Coincident presses and gate edges produce one trigger. */
struct zgate_trigger {
    volatile uint8_t presses;
    uint8_t seen;
    uint8_t high;
};

static inline int zgate_trigger_turn(struct zgate_trigger *t, int detents, int push)
{
    if (!detents && push)
        t->presses = t->presses + 1;
    return 1;
}

static inline int zgate_trigger_read(struct zgate_trigger *t, int high)
{
    uint8_t presses = t->presses;
    int fire = presses != t->seen || (high && !t->high);
    t->seen = presses;
    t->high = high;
    return fire;
}

#endif
