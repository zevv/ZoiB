#ifndef ZMOD_LIVE_BRIDGE_H
#define ZMOD_LIVE_BRIDGE_H

#include <atomic>
#include "zhost.h"

static_assert(std::atomic_int::is_always_lock_free && std::atomic_uint::is_always_lock_free &&
              std::atomic<zoib_result>::is_always_lock_free,
              "The live runner requires always lock-free atomics");

#define LIVE_RATE 48000u

enum class LiveRole { Absent, AudioIn, CvIn, AudioOut, CvOut };

struct live_jack {
    LiveRole role;
    const char *name;
    float *buffer;              /* current cycle's buffer; owned by the RT thread */
    int32_t block[ZOIA_BLOCK];  /* audio block, or CV in block[0] */
    std::atomic_uint knob;      /* latest control value; only for CV inputs */
};

struct live_bridge {
    zinst_t *inst;
    struct live_jack *jacks;
    int count;
    unsigned phase;
    std::atomic<zoib_result> fault; /* first non-OK result stops processing */
    std::atomic_uint bad_rate;      /* first unsupported rate; stops processing */
};

zoib_result live_init(struct live_bridge *b, int fid, const int *opts, size_t count);
void live_destroy(struct live_bridge *b);
zoib_result live_set_knob(struct live_bridge *b, int index, uint16_t value);
void live_rate_changed(struct live_bridge *b, unsigned rate);
void live_process(struct live_bridge *b, uint32_t frames);

#endif
