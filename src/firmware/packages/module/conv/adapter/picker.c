/* Read-only list of prepared IRs. The sampler browser filters for WAVs. */
#include "room.h"
#include "file.h"
#include "zfs.h"
#include "zsched.h"

ZOIB_ASSERT(ROOM_NAME == (int)ZSD_FS_NAME_SIZE, room_name_size);

/* The stock open path scans up to 128 sectors of 16 directory slots. */
enum { MAX_FILES = 128*16, MAX_IRS = 128 };
static struct {
    room_edit_done done;
    uint8_t opts[ZOIA_NOPTS];
    zsd_fs_entry *files;
    int count, cursor, pending, cancelled;
} picker;

int room_browsing(void) { return picker.done != 0; }

int room_special(zinst_t *inst, int index) { return inst && index == 0; }

const char *room_label(int instance, int index, int value)
{
    (void)index; (void)value;
    /* 0x352a8 passes the edited instance in R0. */
    const zinst_t *inst = (const zinst_t *)instance;
    static char name[ROOM_NAME];
    if (!inst || inst != fw_edit_state.inst) return "browse";
    return room_filename(inst->opt+1, name) ? name : "invalid";
}

static void resume(int unused)
{
    (void)unused;
    room_edit_done done = picker.done;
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
    if (room_key(label(picker.cursor), picker.opts+1)) {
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
    char current[ROOM_NAME];
    if (!room_filename(picker.opts+1, current)) current[0] = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint8_t key[ROOM_KEY];
        if (!room_key(picker.files[i].name, key)) continue;
        if (picker.count == MAX_IRS) {
            fw_ui_notice(resume, "Max 128 IRs.\nBACK: return");
            return;
        }
        zsd_fs_entry entry = picker.files[i];
        room_filename(key, entry.name);
        int row = picker.count++;
        while (row && compare(entry.name, picker.files[row-1].name) < 0) {
            picker.files[row] = picker.files[row-1];
            --row;
        }
        picker.files[row] = entry;
    }
    if (!picker.count) {
        fw_ui_notice(resume, "No .ZIR in /ZOIB.\nBACK: return");
        return;
    }
    for (int i = 0; i < picker.count; ++i)
        if (!compare(current, label(i))) picker.cursor = i;
    fw_list_draw_p(picker.count, label, "IR", picker.cursor);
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

void room_pick(zinst_t *inst, int index, room_edit_done done)
{
    (void)index;
    static struct zsched_work item = { .run = scan };
    if (room_browsing()) return;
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
