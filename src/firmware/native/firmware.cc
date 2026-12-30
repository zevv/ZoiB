/* Only the verified, module-facing part of the firmware services. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "zoia.h"

const char *const fw_str_audio_in = "audio in";
const char *const fw_str_audio_out = "audio out";
const char *const fw_str_option_err = "option err";

/* Native counterpart of the firmware's 16-bit phase, signed Q1.31 table. */
int32_t zhost_sine_sample(uint16_t index)
{
    const double sample = sin(index * (0x1.921fb54442d18p2 / 65536.0)) * 0x1p31;

    if (sample >= INT32_MAX)
        return INT32_MAX;
    if (sample <= INT32_MIN)
        return INT32_MIN;

    return (int32_t)sample;
}

static __attribute__((noreturn)) void unsupported(const char *operation)
{
    fprintf(stderr, "zhost: %s\n", operation);
    abort();
}

void *fw_alloc(int kind, unsigned size)
{
    (void)kind;  /* No distinction between firmware heaps on the host. */
    void *p = calloc(1, size ? size : 1);

    if (!p)
        unsupported("fw_alloc failed");  /* No safe unwind through a module hook. */
    return p;
}

void fw_free(void *p)
{
    free(p);
}

zlist_t *fw_list_append(zlist_t **head, void *item)
{
    zlist_t *node = (zlist_t *)fw_alloc(ZALLOC_FAST, sizeof *node);

    node->item = item;

    while (*head)
        head = &(*head)->next;

    *head = node;
    return node;
}

int fw_list_count(const zlist_t *head)
{
    int count = 0;

    for (; head; head = head->next)
        ++count;

    return count;
}

static void default_fmt(zjack_t *jack, int32_t value, char *buf)
{
    (void)jack;
    (void)value;
    (void)buf;

    unsupported("firmware default jack formatter is not available natively");
}

static uint32_t default_level(zjack_t *jack)
{
    (void)jack;

    unsupported("firmware default jack display level is not available natively");
}

zjack_t *fw_jack_new(zinst_t *inst, int dir, int type, const char *name, zjack_fmt_fn fmt,
                     zjack_level_fn level, int arg6)
{
    if ((dir != ZJACK_IN && dir != ZJACK_OUT) || (type != ZJACK_CV && type != ZJACK_AUDIO))
        unsupported("unsupported direction or type in fw_jack_new");

    zjack_t *jack = (zjack_t *)fw_alloc(ZALLOC_FAST, sizeof *jack);

    jack->inst = inst;
    jack->u04 = 1;
    jack->dir = dir;
    jack->type = type;
    jack->name = name;
    if (type == ZJACK_AUDIO)
        jack->buf = (int32_t *)fw_alloc(ZALLOC_SDRAM, ZOIA_BLOCK * sizeof *jack->buf);

    jack->arg6 = arg6;
    jack->fmt = fmt ? fmt : default_fmt;
    jack->level = level ? level : default_level;
    jack->u2c = 1;
    return jack;
}

void fw_jack_free(zjack_t *jack)
{
    if (jack) {
        if (jack->type == ZJACK_AUDIO)
            fw_free(jack->buf);

        fw_free(jack);
    }
}
