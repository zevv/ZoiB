#ifndef ZMOD_LIVE_BRIDGE_H
#define ZMOD_LIVE_BRIDGE_H

#include <stdatomic.h>
#include "zhost.h"

#if ATOMIC_INT_LOCK_FREE != 2
#error "The live runner requires always lock-free int atomics"
#endif

#define LIVE_RATE 48000u

enum live_role { LIVE_ABSENT, LIVE_AUDIO_IN, LIVE_CV_IN, LIVE_AUDIO_OUT, LIVE_CV_OUT };

struct live_jack {
    enum live_role role;
    const char *name;
    float *buffer;              /* current cycle's buffer; owned by the RT thread */
    int32_t block[ZOIA_BLOCK];  /* audio block, or CV in block[0] */
    atomic_uint knob;           /* latest control value; only for CV inputs */
};

struct live_bridge {
    zinst_t *inst;
    struct live_jack *jacks;
    int count;
    unsigned phase;
    atomic_int fault;           /* first non-OK zoib_result; stops processing */
    atomic_uint bad_rate;       /* first unsupported rate; stops processing */
};

zoib_result live_init(struct live_bridge *b, int fid, const int *opts, size_t count);
void live_destroy(struct live_bridge *b);
zoib_result live_set_knob(struct live_bridge *b, int index, uint16_t value);
void live_rate_changed(struct live_bridge *b, unsigned rate);
void live_process(struct live_bridge *b, uint32_t frames);

#endif
