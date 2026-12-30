/* Stock calls of proxy.cc for an unknown instance: fw_str_option_err
 * 0x0109d890, fw_jack_new 0x0003d9d8, which returns one jack, and
 * fw_list_append 0x0001a2b0 for a list of one node. */
#ifndef TEST_STOCK_JACK_H
#define TEST_STOCK_JACK_H
#include "zoia.h"

const char *const fw_str_option_err = "option err";
static zjack_t stock_jack;
static zlist_t stock_node;

zjack_t *fw_jack_new(zinst_t *inst, int dir, int type, const char *name, zjack_fmt_fn fmt,
                     zjack_level_fn level, int arg6)
{
    (void)inst; (void)dir; (void)type; (void)name; (void)fmt; (void)level; (void)arg6;
    return &stock_jack;
}

zlist_t *fw_list_append(zlist_t **head, void *item)
{
    stock_node.item = item;
    stock_node.next = 0;
    *head = &stock_node;
    return &stock_node;
}

#endif
