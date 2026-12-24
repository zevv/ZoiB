#include "display.h"

/* Encode each 2x4 pixel cell as one three-byte UTF-8 Braille character. */
void display_braille(const struct zoib_frame *frame, char out[BRAILLE_BYTES])
{
    static const uint8_t mask[4][2] = {{1,8}, {2,16}, {4,32}, {64,128}};
    for (unsigned y = 0; y < BRAILLE_ROWS; ++y) {
        for (unsigned x = 0; x < BRAILLE_COLS; ++x) {
            unsigned dots = 0;
            for (unsigned j = 0; j < 4; ++j)
                for (unsigned i = 0; i < 2; ++i)
                    if (frame->pixels[4*y + j][2*x + i]) dots |= mask[j][i];
            *out++ = (char)0xe2;
            *out++ = (char)(0xa0 | (dots >> 6));
            *out++ = (char)(0x80 | (dots & 63));
        }
        *out++ = '\n';
    }
}
