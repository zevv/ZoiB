/* ASSET v2 (zasset_api.h): bindings, the file list and the stored
 * reference. The picker returns a copy of the options through the stock
 * completion, unchanged. The screen goes through list.cc only. */
#include "zasset_api.h"
#include "zbase_private.h"
#include "list.h"
#include "zfs.h"
#include "zsched.h"

/* ROW: the stock list widget shows 20 characters per row. */
constexpr int MAX_LISTED = 128, ROW = 20, WORD = 16, SUFFIX = 5, NOTICE = 40;

/* The saveable data of a bound instance. An empty name is the default
 * file of the type. A record of another version or with a name outside
 * zname.h or the suffix is kept as it is and gives ZOIB_EOPTIONS. */
constexpr int RECORD_VERSION = 1;
struct record {
    uint8_t version;
    char name[ZNAME_SIZE]; /* NUL-terminated, NUL-padded */
    uint8_t pad[3];
};
ZOIB_ASSERT(sizeof(struct record) == ZASSET_RECORD_SIZE, asset_record_size);

/* One more entry than listed: it shows that the limit is exceeded. */
struct scan {
    zsd_fs_entry files[MAX_LISTED + 1];
    char rows[MAX_LISTED][ROW + 1];
};

struct binding {
    struct binding *next;
    zinst_t *inst;
    const struct zasset_type *type;
    zasset_changed changed;
    struct record record;
};
static struct binding *bindings;

/* Copies of the type: the instance can go while the picker is open. */
static struct {
    zasset_done done;
    zinst_t *inst;              /* 0 once the instance is freed */
    zasset_changed changed;
    uint8_t opts[ZOIA_NOPTS];
    char current[ZNAME_SIZE];   /* the file at open, for the cursor */
    struct scan *scan;
    int count, pending, cancelled;
    int scanning;               /* the scan item is armed or SDFS borrows files */
    int left;                   /* stock left the screen: end without done */
    char title[WORD], suffix[SUFFIX], plural[WORD];
    char notice[NOTICE];
} picker __asm__("_picker");

static struct binding *find(const zinst_t *inst)
{
    struct binding *b = bindings;
    while (b && b->inst != inst) b = b->next;
    return b;
}

static int fits(const char *s, unsigned size)
{
    unsigned n = 0;
    if (!s) return 0;
    while (s[n]) if (++n == size) return 0;
    return n != 0;
}

static char *append(char *dst, const char *src)
{
    while (*src) *dst++ = *src++;
    *dst = 0;
    return dst;
}

/* Equal without ASCII case, as stock fw_fs_open matches. */
static int same(const char *a, const char *b)
{
    while (*a && zname_upper(*a) == zname_upper(*b)) { ++a; ++b; }
    return *a == *b;
}

/* The file of a binding, or 0 for an invalid record. */
static const char *file_of(const struct binding *b)
{
    const struct record *r = &b->record;
    unsigned n = zname_length(r->name);
    if (r->version != RECORD_VERSION || n == ZNAME_SIZE) return 0;
    if (!n) return b->type->def;
    return zname_ok(r->name, n) && zname_suffix(r->name, n, b->type->suffix) ? r->name : 0;
}

static void set_file(struct binding *b, const char *name)
{
    memset(&b->record, 0, sizeof b->record);
    b->record.version = RECORD_VERSION;
    append(b->record.name, name);
}

zoib_result zasset_bind(zinst_t *inst, const struct zasset_type *type, zasset_changed changed)
{
    if (!inst || !type || !changed || !type->busy || !fits(type->title, WORD) ||
        !fits(type->suffix, SUFFIX) || !fits(type->def, ZNAME_SIZE) || !fits(type->plural, WORD))
        return ZOIB_EINVAL;
    struct binding *b = find(inst);
    if (!b) {
        b = (binding *)fw_alloc(ZALLOC_SDRAM, sizeof *b);
        if (!b) return ZOIB_ENOMEM;
        b->inst = inst;
        set_file(b, "");
        b->next = bindings;
        bindings = b;
    }
    b->type = type;
    b->changed = changed;
    return ZOIB_OK;
}

void zasset_release(zinst_t *inst)
{
    for (struct binding **p = &bindings; *p; p = &(*p)->next) {
        struct binding *b = *p;
        if (b->inst == inst) {
            *p = b->next;
            fw_free(b);
            break;
        }
    }
    if (inst && picker.inst == inst) picker.inst = 0;
}

zoib_result zasset_name(const zinst_t *inst, char *out, unsigned size)
{
    const struct binding *b = find(inst);
    if (!out || size < ZNAME_SIZE) return ZOIB_EINVAL;
    if (!b) return ZOIB_ENOENT;
    const char *name = file_of(b);
    if (!name) return ZOIB_EOPTIONS;
    *out = 0;
    append(out, name);
    return ZOIB_OK;
}

/* Save: a copy of the record, also for an invalid one. An unbound
 * instance saves the default file, so that the size stays fixed. Load:
 * a shorter record is padded with zeros, the bytes beyond the record
 * size are ignored. A load is also the restore of an Undo. */
void zasset_codec(zinst_t *inst, void **buf, unsigned *size, int save)
{
    struct binding *b = find(inst);
    if (!buf || !size) return;
    if (save) {
        struct record *r = (struct record *)fw_alloc(ZALLOC_SDRAM, sizeof *r);
        *buf = r;
        *size = r ? sizeof *r : 0;
        if (!r) return;
        if (b) memcpy(r, &b->record, sizeof *r);
        else memset(r, 0, sizeof *r), r->version = RECORD_VERSION;
        return;
    }
    if (!b || !*buf) return;
    unsigned n = *size < sizeof b->record ? *size : sizeof b->record;
    memset(&b->record, 0, sizeof b->record);
    memcpy(&b->record, *buf, n);
    b->changed(inst);
}

int zasset_special(zinst_t *inst, int index)
{
    return index == 0 && find(inst);
}

/* As the stock sampler browser: 18 characters and ".." for a longer name. */
static void shorten(char *out, const char *name)
{
    unsigned n = zname_length(name), cut = n > ROW;
    if (cut) n = ROW - 2;
    memcpy(out, name, n);
    if (cut) out[n++] = '.', out[n++] = '.';
    out[n] = 0;
}

const char *zasset_label(const zinst_t *inst, int index, int value)
{
    static char label[ROW + 1];
    const struct binding *b = find(inst);
    const char *name;
    (void)index; (void)value;
    /* Other callers do not pass the edited instance. */
    if (!inst || inst != zlist_edited() || !b) return "browse";
    if (!(name = file_of(b))) return "invalid";
    shorten(label, name);
    return label;
}

int zasset_browsing(void)
{
    return picker.done != 0;
}

static void close_picker(void)
{
    if (picker.scan) fw_free(picker.scan);
    picker.scan = 0;
    picker.done = 0;
    picker.inst = 0;
}

static void finish(void)
{
    zasset_done done = picker.done;
    close_picker();
    done(picker.opts);
}

/* A cancel that waited for the scan. */
static void stop(void)
{
    if (picker.left) close_picker();
    else finish();
}

static void notice(const char *head, const char *part, const char *tail)
{
    append(append(append(picker.notice, head), part), tail);
    zlist_notice(finish, picker.notice);
}

static const char *row(int index)
{
    return picker.scan && (unsigned)index < (unsigned)picker.count ? picker.scan->rows[index] : "";
}

static void picked(int index)
{
    struct binding *b = find(picker.inst);
    if ((unsigned)index >= (unsigned)picker.count) return;
    if (picker.inst && b) {
        set_file(b, picker.scan->files[index].name);
        picker.changed(picker.inst);
    }
    finish();
}

static void back(void)
{
    /* Do not free the directory buffer until the accepted operation drains. */
    if (!picker.count) picker.cancelled = 1;
    else finish();
}

/* Stock replaced the screen (a patch load) and will free the instance.
 * Stock never calls the Edit Module completion here: its own leave handler
 * only reverts. done would redraw Edit Module over the next screen, so it
 * must not run. No changed, the options stay as they are. */
static void left(void)
{
    if (!picker.done) return;
    picker.inst = 0;
    picker.left = 1;
    if (picker.scanning) picker.cancelled = 1;
    else close_picker();
}

/* Every file that SDFS lists, in stock order. */
static void show(unsigned n)
{
    struct scan *scan = picker.scan;
    int cursor = 0;
    if (n > MAX_LISTED) {
        notice("Max 128 ", picker.plural, ".\nBACK: return");
        return;
    }
    for (unsigned i = 0; i < n; ++i) {
        shorten(scan->rows[i], scan->files[i].name);
        if (picker.current[0] && same(picker.current, scan->files[i].name)) cursor = i;
    }
    picker.count = n;
    if (!picker.count) {
        notice("No ", picker.suffix, " in /ZOIB.\nBACK: return");
        return;
    }
    zlist_draw(picker.count, picker.title, cursor);
}

static void scan(struct zsched_work *item)
{
    unsigned n = 0;
    int done = 0;
    zoib_result r;
    if (!picker.pending) {
        if (picker.cancelled) { picker.scanning = 0; stop(); return; }
        r = zasset_fs->list(&picker, picker.suffix, 0, picker.scan->files, MAX_LISTED+1);
        picker.pending = r == ZOIB_OK;
    } else {
        r = zasset_fs->poll(&picker, &n, &done);
    }
    if (r == ZOIB_OK && !done) {
        if (zasset_sched->arm_at(item, 0) != ZOIB_OK) {
            /* An accepted transfer still borrows files. Never free it. */
            picker.scan = 0;
            picker.scanning = 0;
            if (picker.left) close_picker();
            else zlist_notice(finish, "SD stopped. Reboot.");
        }
        return;
    }
    picker.pending = picker.scanning = 0;
    if (picker.cancelled) stop();
    else if (r != ZOIB_OK) zlist_notice(finish, "SD read failed.\nBACK: return");
    else show(n);
}

void zasset_pick(zinst_t *inst, int index, zasset_done done)
{
    static const struct zlist_client client = { .row = row, .pick = picked, .back = back, .left = left };
    static struct zsched_work item = { .run = scan };
    const struct binding *b = find(inst);
    (void)index;
    if (picker.done || !b || !done) return;
    const struct zasset_type *t = b->type;
    const char *current = file_of(b);
    picker.done = done;
    picker.inst = inst;
    picker.changed = b->changed;
    picker.count = picker.pending = picker.cancelled = picker.scanning = picker.left = 0;
    memcpy(picker.opts, inst->opt, sizeof picker.opts);
    append(picker.current, current ? current : "");
    append(picker.title, t->title);
    append(picker.suffix, t->suffix);
    append(picker.plural, t->plural);
    /* Handlers first: a notice reports a leave to the client too. The
     * list itself draws only once the scan has finished (list.h). */
    zlist_open(&client);
    if (t->busy()) {
        zlist_notice(finish, "SD busy.\nBACK: return");
        return;
    }
    picker.scan = (struct scan *)fw_alloc(ZALLOC_SDRAM, sizeof *picker.scan);
    if (!picker.scan || zasset_sched->arm_at(&item, 0) != ZOIB_OK) {
        zlist_notice(finish, "Cannot start SD list.\nBACK: return");
        return;
    }
    picker.scanning = 1;
}
