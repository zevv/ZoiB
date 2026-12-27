/* Read-only list of prepared captures. The sampler browser filters for WAVs. */
#include "nam.h"
#include "zoia.h"
#include "zfs.h"
#include "zsched.h"
#include "zstem.h"

#define DEFAULT_NAME "MODEL.ZNA"
#define SUFFIX ".ZNA"
/* The stock open path scans up to 128 sectors of 16 directory slots. */
enum { MAX_FILES = 128*16, MAX_MODELS = 128 };
static struct {
    nam_done done;
    uint8_t opts[ZOIA_NOPTS];
    zsd_fs_entry *files;
    int count, cursor, pending, cancelled;
} picker;

static int browsing(void) { return picker.done != 0; }
static int filename(const uint8_t *key, char *out)
{
    return zstem_decode(key, DEFAULT_NAME, SUFFIX, out);
}

static int accept(unsigned bytes) { return bytes == sizeof(struct nam_file); }

static zoib_result begin(zinst_t *inst, const void *data, unsigned bytes)
{
    struct nam_state *s = inst->state;
    if (!accept(bytes)) return ZOIB_EBADMSG;
    struct nam_file *file = nam_storage(s);
    memcpy(file, data, bytes);
    zoib_result r = nam_prepare(&s->model, file);
    if (r != ZOIB_OK) return r;
    nam_l1_clear(s->fast);
    memset(&s->history, 0, sizeof s->history);
    return ZOIB_OK;
}

const struct asset_format asset_format = {
    .browsing = browsing, .filename = filename, .accept = accept, .begin = begin
};

int nam_special(zinst_t *inst, int index) { return inst && index == 0; }

const char *nam_label(int instance, int index, int value)
{
    (void)index; (void)value;
    const zinst_t *inst = (const zinst_t *)instance;
    static char name[ZSD_FS_NAME_SIZE];
    if (!inst || inst != fw_edit_state.inst) return "browse";
    return filename(inst->opt+1, name) ? name : "invalid";
}

static void resume(int unused)
{
    (void)unused;
    nam_done done = picker.done;
    if (picker.files) fw_free(picker.files);
    picker.files = 0;
    picker.done = 0;
    done(picker.opts);
}

static const char *label(int row)
{
    return picker.files && (unsigned)row < (unsigned)picker.count ? picker.files[row].name : "";
}

static void turn(int delta)
{
    if (!picker.count) return;
    int row = picker.cursor + (int8_t)delta;
    picker.cursor = row < 0 ? 0 : row >= picker.count ? picker.count-1 : row;
    fw_list_cursor_p(picker.cursor);
}

static void push(int arg)
{
    if (arg == 1 || !picker.count) return;
    if (zstem_encode(label(picker.cursor), DEFAULT_NAME, SUFFIX, picker.opts+1)) {
        asset_selected();
        resume(0);
    }
}

static void button(unsigned key, int down)
{
    if (key != 42 || !down) return;
    /* Don't free the directory buffer until the accepted operation drains. */
    if (!picker.count) picker.cancelled = 1;
    else resume(0);
}

static int compare(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a - *b;
}

/* Compact in place. The visible order must not depend on FAT slot reuse. */
static void show(unsigned n)
{
    char current[ZSD_FS_NAME_SIZE];
    if (!filename(picker.opts+1, current)) current[0] = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint8_t key[ZSTEM_BYTES];
        if (!zstem_encode(picker.files[i].name, DEFAULT_NAME, SUFFIX, key)) continue;
        if (picker.count == MAX_MODELS) {
            fw_ui_notice(resume, "Max 128 models.\nBACK: return");
            return;
        }
        zsd_fs_entry entry = picker.files[i];
        filename(key, entry.name);
        int row = picker.count++;
        while (row && compare(entry.name, picker.files[row-1].name) < 0) {
            picker.files[row] = picker.files[row-1];
            --row;
        }
        picker.files[row] = entry;
    }
    if (!picker.count) {
        fw_ui_notice(resume, "No .ZNA in /ZOIB.\nBACK: return");
        return;
    }
    for (int i = 0; i < picker.count; ++i)
        if (!compare(current, label(i))) picker.cursor = i;
    fw_list_draw_p(picker.count, label, "NAM", picker.cursor);
}

static void scan(struct zsched_work *item)
{
    unsigned n = 0;
    int done = 0;
    zoib_result r;
    if (!picker.pending) {
        if (picker.cancelled) { resume(0); return; }
        r = asset_fs->list(&picker, 0, picker.files, MAX_FILES+1);
        picker.pending = r == ZOIB_OK;
    } else {
        r = asset_fs->poll(&picker, &n, &done);
    }
    if (r == ZOIB_OK && !done) {
        if (asset_sched->arm_at(item, 0) != ZOIB_OK) {
            /* An accepted transfer still borrows files. Never free it. */
            picker.files = 0;
            fw_ui_notice(resume, "SD stopped. Reboot.");
        }
        return;
    }
    picker.pending = 0;
    if (picker.cancelled) { resume(0); return; }
    if (r != ZOIB_OK) fw_ui_notice(resume, "SD read failed.\nBACK: return");
    else if (n > MAX_FILES) fw_ui_notice(resume, "Too many files in /ZOIB.\nBACK: return");
    else show(n);
}

void nam_pick(zinst_t *inst, int index, nam_done done)
{
    (void)index;
    static struct zsched_work item = { .run = scan };
    if (browsing()) return;
    picker.done = done;
    picker.cursor = picker.count = picker.pending = picker.cancelled = 0;
    memcpy(picker.opts, inst->opt, sizeof picker.opts);
    if (!asset_can_pick()) { fw_ui_notice(resume, "SD busy.\nBACK: return"); return; }
    picker.files = fw_alloc(ZALLOC_SDRAM, (MAX_FILES+1)*sizeof *picker.files);
    if (!picker.files || asset_sched->arm_at(&item, 0) != ZOIB_OK) {
        fw_ui_notice(resume, "Cannot start SD list.\nBACK: return");
        return;
    }
    /* The stock list latches the first row count for this screen. Install
     * handlers now but draw only once the directory scan has finished. */
    fw_screen_set(turn, push, button, 0, 0, 0);
}
