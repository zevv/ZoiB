#ifndef ZOIB_CLI_DISPLAY_H
#define ZOIB_CLI_DISPLAY_H
#include "../libzoib/display.h"

/* The PIC caches sixteen rows. Tag each slot with its absolute index so
 * evicting a label cannot silently change the current selection. */
struct display_row {
    unsigned index;
    bool valid;
    char label[21];
};
struct display_menu {
    struct display_row rows[16];
    char title[25];
    unsigned count, style;
    int cursor;
    bool selected;
};

/* Decoded contents, not pointers into a transient MIDI batch. */
struct display_screen {
    enum {
        SCREEN_UNKNOWN, SCREEN_BLANK, SCREEN_GRID, SCREEN_CONNECTION, SCREEN_POPUP,
        SCREEN_SLIDER, SCREEN_SCOPE, SCREEN_PROMPT, SCREEN_EDIT, SCREEN_LIST
    } kind;
    union {
        struct display_menu menu;
        struct { char name[17], title[17]; unsigned preset, page, undo; } grid;
        struct { char from[33], output[17], to[33], input[17], value[17]; } cable;
        char message[256];
        struct { char title[17], subtitle[17], value[17]; unsigned flags, knob, cv, page; } slider;
        struct { char title[17], subtitle[17]; unsigned mode; } scope;
        struct { char prompt[17], value[17]; unsigned cursor; } edit;
    };
};

struct display_watch {
    zoib_session *session;
    struct display_cursor cursor;
    struct display_screen screen;
};

unsigned display_top(const struct display_menu *);
const char *display_label(const struct display_menu *, unsigned index);
void display_print(struct display_screen *, const struct display_batch *);
zoib_result display_poll(struct display_watch *);
zoib_result display_snapshot(struct display_screen *, const struct display_batch *);

/* UTF-8: each 2x4 cell occupies three bytes, plus a newline per row. */
enum { BRAILLE_COLS = 64, BRAILLE_ROWS = 16, BRAILLE_STRIDE = BRAILLE_COLS * 3 + 1,
       BRAILLE_BYTES = BRAILLE_STRIDE * BRAILLE_ROWS };
zoib_result display_render(const struct display_screen *, char out[BRAILLE_BYTES]);
#endif
