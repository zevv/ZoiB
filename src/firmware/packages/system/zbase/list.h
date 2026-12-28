/* ZBASE list binding: the stock list screen as rows, a pick and BACK. */
#ifndef ZBASE_LIST_H
#define ZBASE_LIST_H

#include "ztypes.h"

struct zlist_client {
    const char *(*row)(int index);  /* text of a drawn row */
    void (*pick)(int row);          /* push on a row of a drawn list */
    void (*back)(void);             /* BACK, also before the list is drawn */
    void (*left)(void);             /* stock left the screen (patch load):
                                     * close without the completion; the
                                     * editor is reverted afterwards */
};

/* Install the screen handlers. Draws nothing: the stock list latches the
 * row count of its first draw for this screen. Call it before any notice:
 * the notice reports a leave to this client too. */
void zlist_open(const struct zlist_client *client);
/* Draw rows (at least 1) under title, with the cursor on row cursor. */
void zlist_draw(int rows, const char *title, int cursor);
/* Show a stock notice. dismiss runs once when the user leaves it. text
 * must stay valid until then. */
void zlist_notice(void (*dismiss)(void), const char *text);
/* The instance that Edit Module shows, or 0. */
zinst_t *zlist_edited(void);

#endif
