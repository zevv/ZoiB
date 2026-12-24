#ifndef ZOIB_DISPLAY_H
#define ZOIB_DISPLAY_H

#include "zoib.h"
#include "wire/panel.h"
#include <stdbool.h>

/* A zero-initialized cursor attaches to the current screen. Each successful
 * read delivers whole commands up to the first reply's high-water mark. */
struct display_cursor {
    bool active;
    uint32_t next;
};

struct display_batch {
    unsigned size;
    /* Only a matched initial refusal is optional for observers. */
    enum { DISPLAY_CHANGES, DISPLAY_SNAPSHOT, DISPLAY_GAP, DISPLAY_UNAVAILABLE } kind;
    uint8_t bytes[ZPANEL_HISTORY];
};

zoib_result display_read(zoib_session *, struct display_cursor *, struct display_batch *);
#endif
