/*
 * Module proxy — patch load and undo resolve ZMOD_VENDOR_ID here.
 *
 * Init reads the function id from opt[7] and installs the descriptor
 * used for editing, processing and saving. An unknown id leaves all eight
 * option bytes and the saveable data intact in a silent one-jack instance
 * the user can delete.
 */

#include "zoia.h"
#include "zbase_private.h"
#ifndef ZOIB_HOST
#include "zasset_api.h"
#endif

/* Module registry */

static const char empty_str[] = "";

/* New instances resolve the current owner. Old ones keep their descriptor. */
static struct zreg *registry;
static uint32_t generation;

static struct zreg *reg(void)
{
    struct zreg *r = registry;
    return (r && r->version == ZREG_VERSION) ? r : 0;
}

zoib_result zbase_init(struct zreg *r)
{
    if (!r) {
        return ZOIB_EINVAL;
    }
    if (registry && registry != r) {
        return ZOIB_EBUSY;
    }
    if (!registry && r->version == 0) {
        r->version = ZREG_VERSION;
    }
    if (r->version != ZREG_VERSION) {
        return ZOIB_ENOTSUP;
    }

    registry = r;
    return ZOIB_OK;
}

/* Last fallible step of a module install: publish only after checking the
 * descriptor and the exact owner of this FID. */
zoib_result zmod_register(const struct zmod *m, const struct zmod *previous)
{
    if (!m || m->magic != ZMOD_MAGIC || m->fid > ZMOD_MAX_FID ||
        m->vdesc.id != ZMOD_VENDOR_ID || m->nopts > ZMOD_MAX_OPTS ||
        m->vdesc.nopts != m->nopts || !m->callbacks.process ||
        !m->private_size != !m->vdesc.cb[6]) {
        return ZOIB_EINVAL;
    }

    struct zreg *r = reg();
    if (!r) {
        return ZOIB_EIO;
    }

    if (r->by_fid[m->fid] != previous) {
        return previous ? ZOIB_ESTALE : ZOIB_EBUSY;
    }
    if (generation == 0xffffffffu) {
        return ZOIB_ELIMIT;
    }

    r->by_fid[m->fid] = m;
    ++generation;
    return ZOIB_OK;
}

zoib_result zmod_lookup(unsigned fid, const struct zmod **out)
{
    if (fid > ZMOD_MAX_FID || !out) {
        return ZOIB_EINVAL;
    }

    const struct zreg *r = reg();
    if (!r) {
        return ZOIB_EIO;
    }

    const struct zmod *m = r->by_fid[fid];
    if (!m) {
        return ZOIB_ENOENT;
    }

    *out = m;
    return ZOIB_OK;
}

zoib_result zmod_generation(uint32_t *out)
{
    if (!out) {
        return ZOIB_EINVAL;
    }
    if (!reg()) {
        return ZOIB_EIO;
    }

    *out = generation;
    return ZOIB_OK;
}

int zmod_rank(unsigned fid)
{
    const struct zreg *r = reg();
    int n = 0;

    for (unsigned i = 0; r && i < fid && i <= ZMOD_MAX_FID; ++i) {
        n += r->by_fid[i] != 0;
    }
    return n;
}

int zmod_count(void)
{
    return zmod_rank(ZMOD_MAX_FID + 1);
}

/* The i-th occupied entry in ascending FID order (the picker order). */
const struct zmod *zmod_nth(int i)
{
    struct zreg *r = reg();

    if (!r || i < 0 || i > ZMOD_MAX_FID) {
        return 0;
    }

    for (unsigned fid = 0; fid <= ZMOD_MAX_FID; ++fid) {
        if (r->by_fid[fid] && i-- == 0) {
            return r->by_fid[fid];
        }
    }

    return 0;
}


/* Panel metadata — a null module denotes the proxy */

static const struct zmod_opt *opt_of(const struct zmod *m, int opt)
{
    return (m && opt >= 0 && (unsigned)opt < m->nopts) ? &m->opts[opt] : 0;
}

const char *zmod_opt_name(const struct zmod *m, int opt)
{
    const struct zmod_opt *o = opt_of(m, opt);
    return o ? o->name : empty_str;
}

const char *zmod_opt_help(const struct zmod *m, int opt)
{
    const struct zmod_opt *o = opt_of(m, opt);
    return (o && o->help) ? o->help : empty_str;
}

/* Descriptor +1c gives the NUMBER of values of an option: "Edit Module"
 * steps the value modulo this count (0x8237c, 0x34c60). */
int zmod_opt_count(const struct zmod *m, int opt)
{
    const struct zmod_opt *o = opt_of(m, opt);
    return o ? o->nvalues : 1;
}

const char *zmod_opt_value_name(const struct zmod *m, int opt, int value)
{
    const struct zmod_opt *o = opt_of(m, opt);

    if (o && value >= 0 && value < o->nvalues && o->values[value])
        return o->values[value];

    return empty_str;
}

const char *zmod_jack_help(const struct zmod *m, int jack)
{
    if (m && jack >= 0 && (unsigned)jack < m->njacks)
        return m->jacks[jack].help;

    return fw_str_option_err;
}

static void add_jack(zinst_t *inst, int dir, int type, const char *name)
{
    fw_list_append(&inst->jacks, fw_jack_new(inst, dir, type, name, 0, 0, 0));
}


/* Instance lifecycle */

extern const zdesc_t proxy_desc;
extern const zdesc_t unknown_desc;
extern "C" {
static void zmod_codec(zinst_t *inst, void **buf, unsigned *size, int save);
}

/* The jack list of a sub-module has one item per entry of its jack table;
 * an optional jack that the options leave out is a 0 item (as stock). */
int zmod_init(zinst_t *inst, const uint8_t *opts)
{
    const struct zmod *m;
    zoib_result rv = zmod_lookup(opts[ZMOD_ID_BYTE], &m);

    memcpy(inst->opt, opts, ZOIA_NOPTS);
    if (rv != ZOIB_OK) {
        inst->desc = &unknown_desc;
        inst->state = 0;    /* struct raw, after a load with saveable data */
        add_jack(inst, ZJACK_IN, ZJACK_CV, unknown_desc.name);
        return 1;
    }

    inst->desc = &m->vdesc;
    ++registry->live;   /* lookup succeeded; the registry binding is permanent */

    /* A hand-edited patch can contain out-of-range option values. */
    for (unsigned i = 0; i < m->nopts; ++i)
        if (inst->opt[i] >= m->opts[i].nvalues)
            inst->opt[i] = m->opts[i].def;

    for (unsigned i = 0; i < m->njacks; ++i) {
        const struct zmod_jackdef *j = &m->jacks[i];

        if (ZMOD_JACK_ON(j, inst->opt))
            add_jack(inst, j->dir, j->type, j->name);
        else
            fw_list_append(&inst->jacks, 0);    /* the vendor's empty slot */
    }

    if (m->callbacks.init)
        m->callbacks.init(inst, inst->opt);

    return (int)m->njacks;
}

volatile uint32_t zmod_bad_blocks = 0;

/* Only sub-modules use this callback. Their vdesc is the first member
 * of struct zmod, so the descriptor identifies the module.
 * Check opt[7] and the jack roles before handing it the block.
 *
 * A disabled jack normally has a null slot. During an edit the old jack
 * can still be there: Done removes it in the stock edit commit (0x40c3c),
 * Back keeps it.
 * On mismatch count the block and silence the outputs, or trap in a
 * ZCHECK_TRAP build. */
void zmod_process(zinst_t *inst)
{
    const struct zmod *m = (const struct zmod *)inst->desc;
    const zlist_t *n = inst->jacks;

    if (inst->opt[ZMOD_ID_BYTE] != m->fid) {
        goto bad;
    }

    for (unsigned i = 0; i < m->njacks; ++i, n = n->next) {
        if (!n)
            goto bad;

        const zjack_t *j = (const zjack_t *)n->item;
        if (!j ? ZMOD_JACK_ON(&m->jacks[i], inst->opt)
               : (j->dir != m->jacks[i].dir || j->type != m->jacks[i].type))
            goto bad;
    }

    m->callbacks.process(inst);
    return;

bad:
    zmod_bad_blocks = zmod_bad_blocks + 1;
#ifdef ZCHECK_TRAP
    __asm__ volatile(".short 0x0001;");    /* undefined instruction: a fault here */
#endif
    for (n = inst->jacks; n; n = n->next) {
        zjack_t *j = (zjack_t *)n->item;

        if (j && j->dir == ZJACK_OUT) {
            if (j->type == ZJACK_AUDIO)
                memset(j->buf, 0, ZOIA_BLOCK * sizeof(int32_t));
            else
                j->cv = 0;
        }
    }
}

/* Free through the descriptor that created the instance, even if a newer
 * descriptor now owns its FID. */
void zmod_free(zinst_t *inst)
{
    const struct zmod *m = (const struct zmod *)inst->desc;
    struct zreg *r = reg();

    if (inst->desc == &proxy_desc || inst->desc == &unknown_desc || m->magic != ZMOD_MAGIC)
        return;
    if (r && r->live)
        --r->live;
#ifndef ZOIB_HOST
    zasset_release(inst);   /* the native runner has no ASSET */
#endif
    if (m->callbacks.free)
        m->callbacks.free(inst);
}

void zmod_defaults(const struct zmod *m, uint8_t *opts)
{
    memset(opts, 0, ZOIA_NOPTS);

    for (unsigned i = 0; i < m->nopts; ++i)
        opts[i] = m->opts[i].def;

    opts[ZMOD_ID_BYTE] = (uint8_t)m->fid;
}


/* Proxy and unknown function descriptors */

/* The saveable data of an unknown instance, raw, at inst->state (stock
 * fw_inst_free frees it). */
struct raw {
    unsigned size;
    uint8_t bytes[];
};
constexpr int RAW_MAX = 32768;   /* the patch image */

/* Descriptor cb[6]. Stock loads through the template, which is the proxy
 * for every instance of ZMOD_VENDOR_ID: by then init has installed the
 * instance descriptor. An unknown instance keeps the bytes and writes
 * them back on save; a sub-module instance hands them to ASSET, the only
 * owner of saveable data. Save of a sub-module runs its own cb[6]. */
static void zmod_codec(zinst_t *inst, void **buf, unsigned *size, int save)
{
    if (!inst || !buf || !size) return;
    if (inst->desc == &unknown_desc) {
        struct raw *r = (raw *)inst->state;
        if (save) {
            *buf = r ? fw_alloc(ZALLOC_SDRAM, r->size) : 0;
            *size = *buf ? r->size : 0;
            if (*buf) memcpy(*buf, r->bytes, r->size);
        } else if (!r && *buf && *size && *size <= RAW_MAX &&
                   (r = (raw *)fw_alloc(ZALLOC_SDRAM, sizeof *r + *size))) {
            r->size = *size;
            memcpy(r->bytes, *buf, *size);
            inst->state = r;
        }
        return;
    }
#ifndef ZOIB_HOST
    zasset_codec(inst, buf, size, save);   /* the native runner has no ASSET */
#endif
}

static void proxy_process(zinst_t *inst)
{
    (void)inst;     /* never runs: init replaces inst->desc; unknown: silent */
}

static const char *p_opt_name(int o)
{
    return zmod_opt_name(0, o);
}

static const char *p_opt_help(int o)
{
    return zmod_opt_help(0, o);
}

static const char *p_jack_help(int j)
{
    return zmod_jack_help(0, j);
}

static int p_opt_count(int o)
{
    return zmod_opt_count(0, o);
}

static const char *p_opt_value_name(int u, int o, int v)
{
    (void)u;

    return zmod_opt_value_name(0, o, v);
}

#define ZMOD_PROXY_CATEGORY 2   /* same as the hidden mock */
#define PROXY_DESC(name_, help_, defaults_) \
    {                                       \
        .id = ZMOD_VENDOR_ID,               \
        .category = ZMOD_PROXY_CATEGORY,    \
        .flag = 0,                          \
        .nopts = 0,                         \
        .name = (name_),                    \
        .process = proxy_process,           \
        .init = zmod_init,                  \
        .opt_name = p_opt_name,             \
        .opt_help = p_opt_help,             \
        .jack_help = p_jack_help,           \
        .opt_count = p_opt_count,           \
        .opt_value_name = p_opt_value_name, \
        .cb = { 0, 0, 0, 0, 0, (void *)zmod_free, \
                (void *)zmod_codec }, \
        .defaults = (defaults_),            \
        .help = (help_),                    \
    }

const zdesc_t proxy_desc =
    PROXY_DESC("ZoiB", "Use Shift + an empty grid key to choose a module.", 0);
const zdesc_t unknown_desc = PROXY_DESC(
    ZMOD_UNKNOWN_NAME, "Module function not loaded. Do not save: cables may be lost.", 0);

extern "C" const zdesc_t *zmod_proxy_get(void);

const zdesc_t *zmod_proxy_desc(void)
{
    return &proxy_desc;
}

const zdesc_t *zmod_proxy_get(void)
{
    return &proxy_desc;
}

/* The runtime redirects the exact inactive resident CALL on activation. */
ZHOOK_CALL(fw_hook_lookup, zoib_null_get, zmod_proxy_get);
