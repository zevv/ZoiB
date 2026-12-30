/*
 * The sub-module picker opens on Shift + an empty key (grid.cc).
 *
 * It is a vendor screen built from vendor parts, so it looks and works as
 * the browser lists ("Select Category", "Select Module"):
 *   - fw_screen_set (0x80a84) installs the handlers: knob turn, push, the
 *     buttons (back), the shift keys (fw_browser_shift: help, others to
 *     the default) and the key-mark LEDs (fw_browser_leds: the insert key
 *     in fw_browser_state[0]), as fw_browser_open does;
 *   - the generic list widget draws it (fw_list_draw_p, 0x0106dd14 ->
 *     0x3d510: count, name callback, title, cursor) and moves the cursor
 *     (fw_list_cursor_p, 0x0106dd18), as the browser lists do;
 *   - fw_inst_preview marks the keys that the module under the cursor
 *     takes, as the browser preview does.
 * Picker rows are the registered FIDs in ascending order, with gaps omitted.
 * Push: fw_module_edit(0, <sub-module descriptor>, key, <its defaults with
 * the raw FID>): the vendor "Edit Module" of an ordinary module opens.
 * Back from the picker goes to categories on ZoiB. Back from a new edit
 * returns to the remembered stock module list (the vendor removes the
 * new instance, then calls fw_browser_open(key, 1)).
 */

#include "zoia.h"
#include "zbase_private.h"

#define BUTTON_BACK 42

static int pick_cursor;
static unsigned pick_fid;
static uint32_t pick_generation;

/* With no sub-module loaded the list has one line that says so; a push
 * on it does nothing. */
static int pick_rows(void)
{
    int n = zmod_count();
    return n ? n : 1;
}

static const char *pick_name(int i)
{
    const struct zmod *m = zmod_nth(i);
    return m ? m->vdesc.name : "(none loaded)";
}

static void pick_preview(void)
{
    const struct zmod *m = zmod_nth(pick_cursor);
    uint8_t o[ZOIA_NOPTS];

    pick_fid = m ? m->fid : 0;
    if (!m) {
        return;
    }

    zmod_defaults(m, o);
    fw_inst_preview(o, &m->vdesc, m->vdesc.flag);
}

static void pick_draw(uint32_t generation)
{
    pick_generation = generation;
    pick_preview();
    fw_list_draw_p(pick_rows(), pick_name, "ZoiB", pick_cursor);
}

/* A MIDI install can shift a row or replace its descriptor. Refresh the
 * selection by FID and consume this input before accepting another action. */
static int pick_current(void)
{
    uint32_t generation;
    if (zmod_generation(&generation) != ZOIB_OK) {
        return 0;
    }
    if (generation != pick_generation) {
        pick_cursor = zmod_rank(pick_fid);
        pick_draw(generation);
        return 0;
    }
    return 1;
}

static void pick_turn(int delta)
{
    if (!delta || !pick_current()) {
        return;
    }

    /* The stock step helper narrows the sum to a signed byte. */
    int last = pick_rows() - 1;
    pick_cursor += (int8_t)delta;
    if (pick_cursor < 0) {
        pick_cursor = 0;
    } else if (pick_cursor > last) {
        pick_cursor = last;
    }
    pick_preview();
    fw_list_cursor_p(pick_cursor);
}

static void pick_push(int arg)
{
    if (arg == 1 || !pick_current()) {
        return;
    }
    const struct zmod *m = zmod_nth(pick_cursor);
    uint8_t o[ZOIA_NOPTS];

    if (!m) {
        return;
    }

    zmod_defaults(m, o);
    fw_module_edit(0, &m->vdesc, fw_browser_state[0], o);
}

static void pick_button(unsigned button, int down)
{
    if (down && button == BUTTON_BACK) {
        fw_browser_open(fw_browser_state[0], 0);
    }
}

/* fw_browser_state[0] holds the insert key (the browser, or grid.cc). */
void zpick_open(void)
{
    uint32_t generation;
    if (zmod_generation(&generation) != ZOIB_OK) {
        return;
    }
    pick_cursor = 0;
    fw_screen_set((void *)pick_turn, (void *)pick_push, (void *)pick_button, (void *)fw_browser_shift, (void *)fw_browser_leds, 0);
    pick_draw(generation);
}
