/* Shared module-facing types and the actual jack/instance/descriptor layouts.
 * Target offsets are from stock ZOIA 5.41; native builds use native pointers.
 * Offsets not listed are not known. Do not write fields that are not known.
 */
#ifndef ZOIB_ZTYPES_H
#define ZOIB_ZTYPES_H

#include "zint.h"

#define ZOIA_BLOCK      64      /* samples per block (confirmed) */
#define ZOIA_NOPTS      8       /* option bytes in an instance (confirmed) */

/* Jack direction and type: arguments 2 and 3 of fw_jack_new (confirmed). */
#define ZJACK_OUT       0
#define ZJACK_IN        1
#define ZJACK_CV        0       /* one fract32 value per block at +0x14 */
#define ZJACK_AUDIO     1       /* 64 x fract32 buffer at +0x10, from fw_alloc(2, 0x100) */

/* fw_alloc kinds (confirmed): 1 = L1 data first, then SDRAM; other = SDRAM.
 * The memory is zeroed. */
#define ZALLOC_FAST     1
#define ZALLOC_SDRAM    2

typedef struct zlist zlist_t;
typedef struct zinst zinst_t;
typedef struct zjack zjack_t;
typedef struct zdesc zdesc_t;

/* List node, allocated by fw_list_append with fw_alloc(1, 8) (confirmed). */
struct zlist {
    void *item;
    zlist_t *next;
};

/* Formatter: writes the display text of a jack value; at most 16 bytes
 * (stock snprintf at 0x85008, size 0x10) (probable). */
typedef void (*zjack_fmt_fn)(zjack_t *jack, int32_t value, char *buf);
/* Level: returns a 16-bit display level of the jack (probable). */
typedef uint32_t (*zjack_level_fn)(zjack_t *jack);

/* Jack, 0x30 bytes, from fw_alloc(1, 0x30), filled by fw_jack_new (writes
 * confirmed; meanings probable unless marked). */
struct zjack {
    zinst_t *inst;          /* +00 owner (confirmed) */
    uint8_t  u04;           /* +04 set to 1 */
    uint8_t  dir;           /* +05 ZJACK_IN / ZJACK_OUT (confirmed) */
    uint8_t  type;          /* +06 ZJACK_CV / ZJACK_AUDIO (confirmed) */
    uint8_t  u07;           /* +07 set to 0 */
    uint16_t u08;           /* +08 not written by fw_jack_new */
    uint16_t knob;          /* +0a 16-bit knob value, 0 at creation (confirmed, VCA) */
    const char *name;       /* +0c jack name (confirmed) */
    int32_t *buf;           /* +10 audio: 64-sample buffer (confirmed) */
    int32_t  cv;            /* +14 CV: sum of the sources (confirmed, VCA); 0 at creation */
    int32_t  arg6;          /* +18 argument 7 of fw_jack_new; meaning not known */
    zjack_fmt_fn fmt;       /* +1c argument 5, or a default by type and dir (confirmed) */
    zjack_level_fn level;   /* +20 argument 6, or a default by type (confirmed) */
    uint32_t u24;           /* +24 not written */
    /* +28: 5.41 0x3da34 clears it, 0x37774 calls it before stock
     * acceleration; nonzero consumes the turn. 0x37204 reports encoder
     * push transitions with zero detents. */
    int (*turn)(zjack_t *jack, int detents, int push_fine);
    uint32_t u2c;           /* +2c set to 1 */
};

/* Module instance, 0x1c bytes, fw_alloc(1, 0x1c) in fw_inst_new (confirmed). */
struct zinst {
    const zdesc_t *desc;            /* +00 init stores the descriptor (confirmed) */
    uint8_t opt[ZOIA_NOPTS];        /* +04 option bytes, init copies them (confirmed) */
    zlist_t *jacks;                 /* +0c jack list, in jack index order (confirmed) */
    void *state;                    /* +10 module state, if any; fw_inst_free frees it (confirmed) */
    char *name;                     /* +14 the name of the instance (fw_alloc; freed with it) */
    uint8_t page;                   /* +18 page (fw_inst_new) */
    uint8_t color;                  /* +19 color index */
    uint8_t key;                    /* +1a first key */
    uint8_t flag;                   /* +1b min(argument 6 of fw_inst_new, desc->flag) */
};

/* Module descriptor, 0x5c bytes (layout confirmed; callback roles from the
 * inverter and the Audio Panner). */
struct zdesc {
    uint8_t id;             /* +00 module id = patch-file module id (confirmed) */
    uint8_t category;       /* +01 0 interface, 1 audio, 2 CV, 3 analysis, 4 effects */
    uint8_t flag;           /* +02 meaning not known; 0 for inverter and panner */
    uint8_t nopts;          /* +03 option count (confirmed) */
    const char *name;       /* +04 */
    void (*process)(zinst_t *inst);                      /* +08 once per block */
    int (*init)(zinst_t *inst, const uint8_t *opts);     /* +0c returns jack count */
    const char *(*opt_name)(int opt);                    /* +10 "" or "n/a" when invalid */
    const char *(*opt_help)(int opt);                    /* +14 may be null */
    const char *(*jack_help)(int jack);                  /* +18 jack text by jack index */
    int (*opt_count)(int opt);                           /* +1c NUMBER of values of an option
                                                            (Edit Module steps modulo it, 0x8237c) */
    const char *(*opt_value_name)(int instance, int opt, int value); /* +20 Edit Module passes inst in R0 (0x352a8) */
    void *cb[9];            /* +24..+44: [0] special option, [1] open editor, [5] free */
    const uint8_t *defaults; /* +48 the 8 default option bytes for the browser
                               (0x33c54 copies them, else zeros); set in 3 stock
                               modules (ui button, delay line, sequencer) */
    const char *help;       /* +4c module description */
    const uint32_t *extra;  /* +50 optional stock metadata; word 1 == 1 selects key 127 */
    uint32_t u54[2];        /* +54..+58 unknown */
};

/* Compile-time layout checks (target only). */
#ifndef ZOIB_HOST
ZOIB_ASSERT(sizeof(zjack_t) == 0x30, zjack_size);
ZOIB_ASSERT(sizeof(zdesc_t) == 0x5c, zdesc_size);
ZOIB_ASSERT(__builtin_offsetof(zdesc_t, extra) == 0x50, zdesc_extra);
ZOIB_ASSERT(__builtin_offsetof(zdesc_t, help) == 0x4c, zdesc_help);
ZOIB_ASSERT(__builtin_offsetof(zjack_t, fmt) == 0x1c, zjack_fmt);
ZOIB_ASSERT(__builtin_offsetof(zjack_t, turn) == 0x28, zjack_turn);
ZOIB_ASSERT(__builtin_offsetof(zinst_t, state) == 0x10, zinst_state);
ZOIB_ASSERT(sizeof(zinst_t) == 0x1c, zinst_size);
#endif

#endif
