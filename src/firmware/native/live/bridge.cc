/* Bridge JACK buffers of arbitrary length to fixed-size module blocks. */

#include <math.h>
#include <new>
#include <stdlib.h>
#include <string.h>

#include "bridge.h"
#include "zfid.h"

static int32_t to_q31(float f)
{
    if (!isfinite(f)) {
        return 0;
    }
    if (f >= 1.0f) {
        return INT32_MAX;
    }
    if (f <= -1.0f) {
        return INT32_MIN;
    }

    return (int32_t)((double)f * 2147483648.0);
}

static float from_q31(int32_t v)
{
    return (float)((double)v * (1.0 / 2147483648.0));
}


/* Module and jack setup */

zoib_result live_init(struct live_bridge *b, int fid, const int *opts, size_t count)
{
    const char *name;
    const char *help;
    int category;
    int nopts;

    b->inst = nullptr;
    b->jacks = nullptr;
    b->phase = 0;
    b->fault.store(ZOIB_OK, std::memory_order_relaxed);
    b->bad_rate.store(0, std::memory_order_relaxed);

    /* The bridge runs one module, not a graph with shared block time. */
    const Fid id = (Fid)fid;
    if (id == Fid::Transport || id == Fid::SyncLfo || id == Fid::SyncGate ||
        id == Fid::Buffer || id == Fid::Head) {
        return ZOIB_ENOTSUP;
    }
    if (zhost_block_size() != ZOIA_BLOCK) {
        return ZOIB_EINVAL;
    }

    zoib_result rc = zhost_module_info(fid, &name, &help, &category, &nopts, &b->count);

    if (rc != ZOIB_OK) {
        return rc;
    }

    rc = zhost_create(fid, opts, count, &b->inst);
    if (rc != ZOIB_OK) {
        return rc;
    }

    b->jacks = (live_jack *)calloc(b->count, sizeof *b->jacks);
    if (b->count && !b->jacks) {
        live_destroy(b);
        return ZOIB_ENOMEM;
    }

    for (int i = 0; i < b->count; ++i) {
        auto *j = new (b->jacks + i) live_jack{};
        const char *dir;
        const char *kind;
        int when;
        int mask;
        int present;
        uint16_t knob;

        rc = zhost_has_jack(b->inst, i, &present);
        if (rc != ZOIB_OK) {
            break;
        }
        if (!present) {
            continue;
        }

        rc = zhost_jack_info(fid, i, &j->name, &help, &dir, &kind, &when, &mask);
        if (rc != ZOIB_OK) {
            break;
        }

        if (!strcmp(dir, "in")) {
            j->role = !strcmp(kind, "audio") ? LiveRole::AudioIn : LiveRole::CvIn;
            if (j->role == LiveRole::CvIn) {
                rc = zhost_read_knob(b->inst, i, &knob);
                if (rc != ZOIB_OK) {
                    break;
                }

                j->knob.store(knob, std::memory_order_relaxed);
            }
        } else {
            j->role = !strcmp(kind, "audio") ? LiveRole::AudioOut : LiveRole::CvOut;
        }
    }

    if (rc != ZOIB_OK) {
        live_destroy(b);
    }

    return rc;
}

void live_destroy(struct live_bridge *b)
{
    free(b->jacks);
    zhost_destroy(b->inst);
    b->jacks = nullptr;
    b->inst = nullptr;
    b->count = 0;
}

zoib_result live_set_knob(struct live_bridge *b, int index, uint16_t value)
{
    if (index < 0 || index >= b->count) {
        return ZOIB_EINVAL;
    }
    if (b->jacks[index].role == LiveRole::Absent) {
        return ZOIB_ENOENT;
    }
    if (b->jacks[index].role != LiveRole::CvIn) {
        return ZOIB_EWIRING;
    }

    b->jacks[index].knob.store(value);
    return ZOIB_OK;
}

void live_rate_changed(struct live_bridge *b, unsigned rate)
{
    if (rate != LIVE_RATE) {
        unsigned unset = 0;

        b->bad_rate.compare_exchange_strong(unset, rate ? rate : (unsigned)-1);
    }
}


/* Block processing */

static zoib_result process_block(struct live_bridge *b)
{
    zoib_result rc;

    for (int i = 0; i < b->count; ++i) {
        struct live_jack *j = &b->jacks[i];

        if (j->role == LiveRole::AudioIn) {
            rc = zhost_write_audio(b->inst, i, j->block, ZOIA_BLOCK);
        } else if (j->role == LiveRole::CvIn) {
            rc = zhost_write_cv(b->inst, i, j->block[0]);
            if (rc == ZOIB_OK) {
                rc = zhost_write_knob(b->inst, i, j->knob.load());
            }
        } else {
            continue;
        }

        if (rc != ZOIB_OK) {
            return rc;
        }
    }

    rc = zhost_process(b->inst);
    if (rc != ZOIB_OK) {
        return rc;
    }

    for (int i = 0; i < b->count; ++i) {
        struct live_jack *j = &b->jacks[i];

        if (j->role == LiveRole::AudioOut) {
            rc = zhost_read_audio(b->inst, i, j->block, ZOIA_BLOCK);
        } else if (j->role == LiveRole::CvOut) {
            rc = zhost_read_cv(b->inst, i, j->block);
        } else {
            continue;
        }
        if (rc != ZOIB_OK) {
            return rc;
        }
    }

    return ZOIB_OK;
}

void live_process(struct live_bridge *b, uint32_t frames)
{
    uint32_t offset = 0;
    unsigned phase = b->phase;
    zoib_result rc = ZOIB_OK;

    if (!frames) {
        return;
    }
    if (b->fault.load() != ZOIB_OK || b->bad_rate.load()) {
        goto silence;
    }

    for (int i = 0; i < b->count; ++i) {
        if (b->jacks[i].role != LiveRole::Absent && !b->jacks[i].buffer) {
            rc = ZOIB_EINVAL;
            goto silence;
        }
    }

    /* Play the previous block while collecting this one. This adds exactly
     * one block of latency, even if JACK changes quantum mid-block. */
    while (offset < frames) {
        unsigned n = ZOIA_BLOCK - phase;

        if (frames - offset < n) {
            n = frames - offset;
        }

        for (int i = 0; i < b->count; ++i) {
            struct live_jack *j = &b->jacks[i];

            switch (j->role) {
            case LiveRole::AudioIn:
                for (unsigned k = 0; k < n; ++k) {
                    j->block[phase + k] = to_q31(j->buffer[offset + k]);
                }
                break;
            case LiveRole::CvIn:
                if (!phase) {
                    j->block[0] = to_q31(j->buffer[offset]);
                }
                break;
            case LiveRole::AudioOut:
                for (unsigned k = 0; k < n; ++k) {
                    j->buffer[offset + k] = from_q31(j->block[phase + k]);
                }
                break;
            case LiveRole::CvOut:
                for (unsigned k = 0; k < n; ++k) {
                    j->buffer[offset + k] = from_q31(j->block[0]);
                }
                break;
            case LiveRole::Absent:
                break;
            }
        }

        offset += n;
        phase += n;
        if (b->bad_rate.load()) {
            goto silence;
        }

        if (phase == ZOIA_BLOCK) {
            rc = process_block(b);
            if (rc != ZOIB_OK || b->bad_rate.load()) {
                goto silence;
            }

            phase = 0;
        }
    }

    b->phase = phase;
    return;

silence:
    for (int i = 0; i < b->count; ++i) {
        const struct live_jack *j = &b->jacks[i];

        if ((j->role == LiveRole::AudioOut || j->role == LiveRole::CvOut) && j->buffer) {
            memset(j->buffer, 0, (size_t)frames * sizeof *j->buffer);
        }
    }

    /* Only the RT thread writes fault; later cycles mute without replacing it. */
    if (rc != ZOIB_OK) {
        b->fault.store(rc);
    }
}
