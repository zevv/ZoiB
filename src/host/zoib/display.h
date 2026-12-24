#ifndef ZOIB_CLI_DISPLAY_H
#define ZOIB_CLI_DISPLAY_H
#include "zoib.h"

enum { BRAILLE_COLS = 64, BRAILLE_ROWS = 16, BRAILLE_STRIDE = BRAILLE_COLS * 3 + 1,
       BRAILLE_BYTES = BRAILLE_STRIDE * BRAILLE_ROWS };
void display_braille(const struct zoib_frame *, char out[BRAILLE_BYTES]);
zoib_result display_print(zoib_display *);
struct display_watch { zoib_display *display; int active; };
zoib_result display_poll(struct display_watch *);
#endif
