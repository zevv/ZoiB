#ifndef ZOIB_CLI_DISPLAY_H
#define ZOIB_CLI_DISPLAY_H
#include "zoib.h"

constexpr int BRAILLE_COLS = 64;
constexpr int BRAILLE_ROWS = 16;
constexpr int BRAILLE_STRIDE = BRAILLE_COLS * 3 + 1;
constexpr int BRAILLE_BYTES = BRAILLE_STRIDE * BRAILLE_ROWS;
void display_braille(const struct zoib_frame *, char out[BRAILLE_BYTES]);
struct display_format {
    const char *name;
    unsigned fps; /* Zero for a snapshot. */
    int (*write)(const struct zoib_frame *, unsigned header_fps);
};
extern const struct display_format display_formats[]; /* Default first, nullptr name terminates. */
const struct display_format *display_format(const char *name);
zoib_result display_render(zoib_display *, const struct display_format *);
zoib_result display_print(zoib_display *);
struct display_watch { zoib_display *display; int active; };
zoib_result display_poll(struct display_watch *);
#endif
