/* Mock the stock module list and graph busy flags before including firmware. */
#ifndef TEST_STOCK_MODULES_H
#define TEST_STOCK_MODULES_H
#include "ztypes.h"

static zlist_t *stock_modules;
static unsigned fw_load_state;
static int stock_graph_busy;

static zlist_t *fw_modules(void) { return stock_modules; }
static int fw_graph_busy(void) { return stock_graph_busy; }

static inline void stock_modules_reset(void)
{
    stock_modules = 0;
    fw_load_state = 0;
    stock_graph_busy = 0;
}

#endif
