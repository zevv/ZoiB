/* The only file of the ASSET picker that uses stock UI symbols. The stock
 * list widget draws and scrolls (fw_list_draw_p, fw_list_cursor_p); this
 * file keeps the cursor and the input rules. */
#include "zoia.h"
#include "list.h"

#define BUTTON_BACK 42

static const struct zlist_client *client;
static int rows, cursor;
static void (*dismiss_fn)(void);

static void turn(int delta)
{
    if (!rows) return;
    /* The stock step helper narrows the sum to a signed byte. */
    int row = cursor + (int8_t)delta;
    cursor = row < 0 ? 0 : row >= rows ? rows - 1 : row;
    fw_list_cursor_p(cursor);
}

static void push(int arg)
{
    if (arg == 1 || !rows) return;
    client->pick(cursor);
}

static void button(unsigned key, int down)
{
    if (key == BUTTON_BACK && down) client->back();
}

/* Sixth screen handler: stock calls it when it replaces the screen without
 * our input, for example at a patch load (0x80f28). The stock list of the
 * SAMPLER browser and the stock notice leave it empty; Edit Module itself
 * installs fw_edit_leave. We stand in for Edit Module, so we close the
 * client and then do what Edit Module does: revert the edit. */
static void leave(void)
{
    rows = 0;
    if (client) client->left();
    fw_edit_leave();
}

void zlist_open(const struct zlist_client *c)
{
    client = c;
    rows = cursor = 0;
    fw_screen_set((void *)turn, (void *)push, (void *)button, 0, 0, (void *)leave);
}

void zlist_draw(int n, const char *title, int at)
{
    rows = n;
    cursor = at;
    fw_list_draw_p(n, client->row, title, at);
}

static void dismissed(int unused)
{
    (void)unused;
    dismiss_fn();
}

void zlist_notice(void (*dismiss)(void), const char *text)
{
    rows = 0;
    dismiss_fn = dismiss;
    fw_ui_notice(dismissed, text);
    fw_ui_handlers[3] = leave;  /* the stock notice has no leave handler */
}

zinst_t *zlist_edited(void)
{
    return fw_edit_state.inst;
}
