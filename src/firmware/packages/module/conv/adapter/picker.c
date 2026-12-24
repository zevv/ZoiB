/* Stock 5.41 Edit Module (0x34f64) → SAMPLER's WAV browser (0x5242a).
 * Use our own completion, NOT the sampler's state-mutating 0x52280. */
#include "room.h"
#include "file.h"
#include "fs.h"

ZOIB_ASSERT(ROOM_NAME == (int)ZSD_FS_NAME_SIZE, room_name_size);

static struct {
    room_edit_done done;
    uint8_t opts[ZOIA_NOPTS];
    char path[513]; /* stock browser's path buffer size */
} picker;

int room_browsing(void)
{
    return picker.done != 0;
}

int room_special(zinst_t *inst, int index)
{
    return inst && index == 0;
}

const char *room_label(int instance, int index, int value)
{
    (void)index;
    (void)value;
    /* 0x352a8 passes the edited instance in R0. */
    const zinst_t *inst = (const zinst_t *)instance;
    static char name[ROOM_NAME];
    if (!inst || inst != fw_edit_state.inst) return "browse";
    return room_filename(inst->opt+1, name) ? name : "invalid";
}

static void resume_edit(int unused)
{
    (void)unused;
    room_edit_done done = picker.done;
    picker.done = 0;
    done(picker.opts);
}

static void selected(int accepted, const char *path, unsigned channels)
{
    (void)channels; /* The reader obtains the actual format from the file. */
    if (accepted) {
        uint8_t key[ROOM_KEY];
        if (!path || !room_key(path, key)) {
            fw_ui_notice(resume_edit, "Use WAVs in /ZOIB.\n1-8 chars: A-Z 0-9 _ -\nBACK: return");
            return;
        }
        memcpy(picker.opts+1, key, sizeof key);
        asset_selected();
    }
    resume_edit(0);
}

/* Keep SAMPLER's list, cursor and navigation. Its file action would ask
 * to write a converted copy before returning the path. Instead, construct
 * the path and use the normal confirmation/cleanup without opening the WAV.
 * Reloading a directory reinstalls stock handlers, so wrap it again. */
static void bind_browser(void);

static void push(int arg)
{
    unsigned row = fw_wav_cursor;
    if (arg == 1 || row < 2 || row >= fw_wav_rows || !fw_wav_entries) return;
    const struct fw_entry *entry = fw_wav_entries[row-2];
    if (entry->is_dir) {
        fw_wav_push(arg);
        bind_browser();
    } else {
        fw_wav_path(entry->name);
        fw_wav_confirm(1);
    }
}

static void button(unsigned key, int down)
{
    fw_wav_button(key, down);
    if (down && key == 42) bind_browser(); /* Back to parent, or cancelled at root */
}

static void bind_browser(void)
{
    if (picker.done && fw_screen_turn == (void (*)(void))fw_wav_turn)
        fw_screen_set(fw_wav_turn, push, button, 0, 0, 0);
}

void room_pick(zinst_t *inst, int index, room_edit_done done)
{
    (void)index;
    if (room_browsing()) return;
    picker.done = done;
    memcpy(picker.opts, inst->opt, sizeof picker.opts);
    zoib_result state = asset_can_pick() ? zsd_fs_ready() : ZOIB_EBUSY;
    if (state == ZOIB_EBUSY) {
        fw_ui_notice(resume_edit, "SD busy. Try again.\nBACK: return");
        return;
    }
    if (state != ZOIB_OK) {
        fw_ui_notice(resume_edit, "SD not ready.\nBACK: return");
        return;
    }
    memcpy(picker.path, ROOM_DIRECTORY, sizeof ROOM_DIRECTORY);
    if (!room_filename(inst->opt+1, picker.path+sizeof ROOM_DIRECTORY-1)) picker.path[0] = 0;
    fw_wav_browser(picker.path, 2, selected);
    bind_browser();
}
