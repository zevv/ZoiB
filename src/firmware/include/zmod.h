/* zmod.h: our sub-modules behind the proxy module (packages/system/zbase/proxy.cc).
 *
 * Each function is a sub-module under packages/module/<name>/, registered
 * with ZMOD_REGISTER().
 *
 * An instance gets its sub-module at insert and keeps it for life. Its
 * descriptor has ZMOD_VENDOR_ID and its own name, help, options and jacks.
 * For patch load and undo, fw_template_by_id returns the proxy for that
 * id, and zmod_init selects the instance descriptor by function id.
 * Use the hidden mock lookup (250); id 47 is always stock CV Loop.
 *
 * opt[0..6] are the sub-module's up to seven options. With vendor id 250,
 * opt[7] is the raw function id (0..255). An unregistered function id gives
 * an inert one-jack instance without changing the saved bytes.
 *
 * Rules for a sub-module (build/zmods.py checks them):
 * - use shared (include/, lib/) or package-local headers. Start with zmod_io.h for
 *   declarations, signal access, state and fixed-point math;
 * - register exactly one descriptor per module. Helpers may be shared between
 *   its source files, never between modules. Keep other functions static;
 * - define no writable DSP data (.data, .bss): state lives at inst->state;
 * - use the module helpers and ztime.h for portable DSP. Include zoia.h
 *   explicitly when using stock firmware declarations.
 * The function id is stored in patches: never change it, never reuse it.
 */
#ifndef ZMOD_H
#define ZMOD_H

#include "ztypes.h"
#include "zmod_variant.h"
#include "zpackage.h"
#include "zfid.h"
#include "zpatchmeta.h"

#define ZMOD_MAX_OPTS   7
#define ZMOD_ID_BYTE    7       /* opt[7] = raw function id */
#define ZMOD_MAX_FID    255
#define ZMOD_MAX_VALUES 16

/* Descriptor category, independent of picker order. */
enum class ModuleCategory : unsigned {
    Interface = 0, Audio = 1, Cv = 2, Analysis = 3, Effect = 4
};

struct zmod_opt {
    const char *name;           /* shown in "Edit Module" */
    const char *help;           /* option help text, or 0 */
    uint8_t nvalues;            /* values 0 .. nvalues - 1 */
    uint8_t def;                /* default value */
    const char *values[ZMOD_MAX_VALUES];    /* value names */
};

/* A jack of a sub-module: the proxy creates the jacks from this table, in
 * this order (jack index = table index), before the sub-module's init, and
 * checks them before each process call (zmod_process).
 * An optional jack follows the vendor's rule for stock modules (audio
 * input "left", audio output "gain control"): the jack list always has
 * njacks items, and the item of a jack that the options leave out is 0.
 * The jack is present when mask is 0, or when bit opt[when] of mask is
 * set. While "Edit Module" is open, the item of a jack that the new options
 * leave out still holds the old jack (the vendor deletes it at Done): the
 * process function must decide on the option, never on the item. */
struct zmod_jackdef {
    uint8_t dir;                /* ZJACK_IN / ZJACK_OUT */
    uint8_t type;               /* ZJACK_CV / ZJACK_AUDIO */
    uint8_t when;               /* option index that decides presence */
    uint8_t mask;               /* 0: always present; else bit per value */
    const char *name;           /* jack name (fw_jack_new) */
    const char *help;           /* jack help text */
};
#define ZMOD_JACK_ON(j, opt) (!(j)->mask || (((j)->mask >> (opt)[(j)->when]) & 1))

struct zmod_callbacks {
    /* init: enabled jacks exist. The instance owns inst->state. */
    void (*init)(zinst_t *inst, const uint8_t *opts);
    /* process: required. The proxy checks identity and jack roles first. */
    void (*process)(zinst_t *inst);
    /* free: jacks are gone. Release resources beyond inst->state only. */
    void (*free)(zinst_t *inst);
};

struct zmod {
    zdesc_t vdesc;              /* vendor-format descriptor of this function */
    uint32_t magic;             /* ZMOD_MAGIC */
    uint32_t fid;               /* stable function id, 0..255 (opt[7] = fid) */
    uint32_t nopts;             /* options of the sub-module, 0..ZMOD_MAX_OPTS */
    const struct zmod_opt *opts;
    const struct zmod_jackdef *jacks;   /* by jack index */
    uint32_t njacks;            /* entries of jacks */
    struct zmod_callbacks callbacks;
    /* Bytes of saveable data per instance: the patch record carries them
     * after the parameters, and vdesc.cb[6] writes them. 0: none. PATCHMID
     * validates the record size against it. */
    uint32_t private_size;
    /* Per-instance metrics: this module's slice of the package metric table. */
    const struct zmetric *metrics;
    uint32_t nmetrics;
};

#define ZMOD_MAGIC      0x444f4d5a      /* "ZMOD" */
#define ZMOD_SIZE       0x8c
#ifndef ZOIB_HOST
ZOIB_ASSERT(sizeof(struct zmod) == ZMOD_SIZE, zmod_size);
/* Also read directly by the package validator (build/zmods.py). */
ZOIB_ASSERT(__builtin_offsetof(struct zmod, magic) == 0x5c, zmod_magic);
ZOIB_ASSERT(__builtin_offsetof(struct zmod, callbacks.process) == 0x78, zmod_process_offset);
/* build/zmods.py walks the option and jack tables through their relocations. */
ZOIB_ASSERT(__builtin_offsetof(struct zmod, opts) == 0x68, zmod_options_offset);
ZOIB_ASSERT(__builtin_offsetof(struct zmod, jacks) == 0x6c, zmod_jacks_offset);
ZOIB_ASSERT(__builtin_offsetof(struct zmod, njacks) == 0x70, zmod_njacks_offset);
ZOIB_ASSERT(__builtin_offsetof(struct zmod, private_size) == 0x80, zmod_private_size_offset);
ZOIB_ASSERT(__builtin_offsetof(struct zmod, metrics) == 0x84, zmod_metrics_offset);
ZOIB_ASSERT(__builtin_offsetof(struct zmod, nmetrics) == 0x88, zmod_nmetrics_offset);
ZOIB_ASSERT(sizeof(struct zmod_opt) == 76 && __builtin_offsetof(struct zmod_opt, values) == 12, zmod_option_layout);
ZOIB_ASSERT(sizeof(struct zmod_jackdef) == 12 && __builtin_offsetof(struct zmod_jackdef, name) == 4, zmod_jack_layout);
#endif

/* Descriptor entry points used by ZMOD_REGISTER and its module binding. */
int zmod_init(zinst_t *inst, const uint8_t *opts);
void zmod_free(zinst_t *inst);
/* Checks the instance before calling its process callback; on a mismatch,
 * clears the audio and CV outputs (ZCHECK_TRAP builds also trap). */
void zmod_process(zinst_t *inst);
const char *zmod_opt_name(const struct zmod *m, int opt);
const char *zmod_opt_help(const struct zmod *m, int opt);
const char *zmod_jack_help(const struct zmod *m, int jack);
int zmod_opt_count(const struct zmod *m, int opt);     /* number of values */
const char *zmod_opt_value_name(const struct zmod *m, int opt, int value);

/* The jack with index i of an instance (no check). */
static inline zjack_t *zmod_jack_at(const zinst_t *inst, int i)
{
    const zlist_t *n = inst->jacks;
    while (i-- > 0) {
        n = n->next;
    }
    return (zjack_t *)n->item;
}

/* Only the ABI record is shipped. Deduce counts from static arrays so
 * descriptor pointers and extents cannot be specified independently. */
/* g++ "non-trivial designated initializers not supported": a [INDEX] entry is out of order, doubled or skipped. */
template<class T>
struct zmod_table {
    const T *items = nullptr;
    unsigned count = 0;
    constexpr zmod_table() = default;
    template<unsigned N>
    consteval zmod_table(const T (&table)[N]) : items(table), count(N) {}
};

// Sparse by jack index. Missing CV inputs start at zero and use normalized units.
// This table is a build input, not part of zmod or the package ABI.
struct zmod_knob {
    unsigned jack;
    uint16_t initial;
    PatchCurve curve = PatchCurve::Raw;
};

struct zmod_spec {
    Fid fid;
    Quality quality;
    const char *name;
    ModuleCategory category;
    const char *help;
    zmod_table<zmod_opt> options;
    zmod_table<zmod_jackdef> jacks;
    zoibpatch_group group = ZOIBPATCH_CONTROL;
    zmod_table<zmod_knob> knobs;
    zmod_table<zmetric> metrics;
    struct zmod_callbacks callbacks;

    consteval zmod_spec bind(zmod_callbacks functions, zmod_table<zmetric> table = {}) const {
        auto spec = *this;
        spec.callbacks = functions;
        spec.metrics = table;
        return spec;
    }

    constexpr zmod_knob knob(unsigned jack) const {
        for (unsigned i = 0; i < knobs.count; ++i)
            if (knobs.items[i].jack == jack) return knobs.items[i];
        return {jack, 0};
    }
};

/* The spec references the original, section-placed metrics. */
#define ZMOD_METRIC_TABLE(table, ...) \
    static constexpr zmetric table[] \
        __attribute__((section(ZMETRIC_SECTION), used, aligned(4))) = { __VA_ARGS__ }
/* A uint32_t member of the instance state. */
#define ZMOD_METRIC_VAR(id, type, member) \
    ZMETRIC_ITEM(id, ZMET_INSTANCE, MetricForm::Variable, offset, __builtin_offsetof(type, member), \
                 __is_same(decltype(((type *)0)->member), uint32_t) && \
                 !(__builtin_offsetof(type, member) & 3))
#define ZMOD_METRIC_FN(id, fn) \
    ZMETRIC_ITEM(id, ZMET_INSTANCE, MetricForm::Function, instance, fn, \
                 __is_same(decltype(fn), uint32_t (struct zinst *)))
/* Populate both fields of the fixed-size option record. */
template<unsigned initial, unsigned N>
consteval unsigned zmod_values(const char *const (&)[N])
{
    static_assert(initial < N && N <= ZMOD_MAX_VALUES, "invalid option range");
    return N;
}
#define ZMOD_VALUES(default_, ...) .nvalues = zmod_values<default_>({ __VA_ARGS__ }), \
    .def = (default_), .values = { __VA_ARGS__ }

#define ZMOD_AUDIO_IN(...)  { .dir = ZJACK_IN,  .type = ZJACK_AUDIO, __VA_ARGS__ }
#define ZMOD_AUDIO_OUT(...) { .dir = ZJACK_OUT, .type = ZJACK_AUDIO, __VA_ARGS__ }
#define ZMOD_CV_IN(...)     { .dir = ZJACK_IN,  .type = ZJACK_CV,    __VA_ARGS__ }
#define ZMOD_CV_OUT(...)    { .dir = ZJACK_OUT, .type = ZJACK_CV,    __VA_ARGS__ }

/* Native ELF discovery uses a C-identifier section name and naturally
 * aligned records so __start_zmods..__stop_zmods can be walked as an array. */
#ifdef ZOIB_HOST
#define ZMOD_SECTION "zmods"
#define ZMOD_ALIGN   __alignof__(struct zmod)
#else
#define ZMOD_SECTION ".zmods"
#define ZMOD_ALIGN   4
#endif

/* Ordinary modules use the option table for labels and have no editor hooks. */
#define ZMOD_REGISTER(c) ZMOD_REGISTER_EDITOR(c, 0, 0, 0, 0, 0)

/* Firmware 5.41 special-option callbacks at descriptor offsets +0x24/+0x28.
 * The editor passes the edited instance as the label's first argument.
 * codec is the saveable-data callback at +0x3c for SAVE and Undo; stock
 * loads through the proxy descriptor (zbase/proxy.cc). size is the bytes it
 * writes (struct zmod.private_size). */
#define ZMOD_REGISTER_EDITOR(c, label, special, pick, codec, size) \
    static_assert((c).options.count <= ZMOD_MAX_OPTS && (uint32_t)(c).fid <= ZMOD_MAX_FID); \
    ZOIB_QUALITY((c).quality); \
    extern const struct zmod zmod_rec_##c; \
    static const char *c##_v_opt_name(int o) { return zmod_opt_name(&zmod_rec_##c, o); } \
    static const char *c##_v_opt_help(int o) { return zmod_opt_help(&zmod_rec_##c, o); } \
    static const char *c##_v_jack_help(int j) { return zmod_jack_help(&zmod_rec_##c, j); } \
    static int c##_v_opt_count(int o) { return zmod_opt_count(&zmod_rec_##c, o); } \
    static const char *c##_v_opt_value_name(int u, int o, int v) \
    { \
        const char *(*const name)(int, int, int) = label; \
        return name ? name(u, o, v) : zmod_opt_value_name(&zmod_rec_##c, o, v); \
    } \
    const struct zmod zmod_rec_##c __attribute__((section(ZMOD_SECTION), used, aligned(ZMOD_ALIGN))) = { \
        .vdesc = { \
            .id = ZMOD_VENDOR_ID, .category = (uint8_t)(c).category, .nopts = (c).options.count, \
            .name = (c).name, .process = zmod_process, .init = zmod_init, \
            .opt_name = c##_v_opt_name, .opt_help = c##_v_opt_help, .jack_help = c##_v_jack_help, \
            .opt_count = c##_v_opt_count, .opt_value_name = c##_v_opt_value_name, \
            .cb = { (void *)special, (void *)pick, 0, 0, 0, (void *)zmod_free, \
                    (void *)codec }, .help = (c).help, \
        }, \
        .magic = ZMOD_MAGIC, .fid = (uint32_t)(c).fid, \
        .nopts = (c).options.count, .opts = (c).options.items, \
        .jacks = (c).jacks.items, .njacks = (c).jacks.count, \
        .callbacks = (c).callbacks, .private_size = (size), \
        .metrics = (c).metrics.items, .nmetrics = (c).metrics.count, \
    }

#endif
