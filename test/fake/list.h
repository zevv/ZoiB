/* Fake ZBASE list binding (zbase/list.h): records the screen, injects
 * input. Include it once per runner, before the source under test. */
#ifndef TEST_FAKE_LIST_H
#define TEST_FAKE_LIST_H
#include <string.h>
#include "../../src/firmware/packages/system/zbase/list.h"

static struct {
    const struct zlist_client *client;  /* last zlist_open */
    int opens, draws, notices;
    int rows, cursor;                   /* last zlist_draw */
    const char *title;
    const char *notice;                 /* last notice text, until dismissed */
    void (*dismiss)(void);
    zinst_t *edited;
} fake_list;

void zlist_open(const struct zlist_client *client)
{
    ++fake_list.opens;
    fake_list.client = client;
    fake_list.rows = 0;
}

void zlist_draw(int rows, const char *title, int cursor)
{
    ++fake_list.draws;
    fake_list.rows = rows;
    fake_list.title = title;
    fake_list.cursor = cursor;
}

void zlist_notice(void (*dismiss)(void), const char *text)
{
    ++fake_list.notices;
    fake_list.rows = 0;
    fake_list.notice = text;
    fake_list.dismiss = dismiss;
}

zinst_t *zlist_edited(void) { return fake_list.edited; }

static const char *fake_list_row(int index) { return fake_list.client->row(index); }
static void fake_list_pick(int row) { fake_list.client->pick(row); }
static void fake_list_back(void) { fake_list.client->back(); }

/* As list.cc leave(): stock replaced the list or a notice (a patch load).
 * The stock notice forgets its dismiss callback. */
static void fake_list_leave(void)
{
    fake_list.dismiss = 0;
    fake_list.notice = 0;
    fake_list.rows = 0;
    fake_list.client->left();
}

static void fake_list_dismiss(void)
{
    void (*dismiss)(void) = fake_list.dismiss;
    fake_list.dismiss = 0;
    fake_list.notice = 0;
    dismiss();
}

/* No screen, no edited instance. */
static void fake_list_reset(void)
{
    memset(&fake_list, 0, sizeof fake_list);
}

#endif
