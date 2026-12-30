#include "display.h"
#include "stream.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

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

static int braille(const struct zoib_frame *frame, unsigned header_fps)
{
    (void)header_fps;
    char out[BRAILLE_BYTES];
    display_braille(frame, out);
    return fwrite(out, 1, sizeof out, stdout) == sizeof out;
}

static int y4m(const struct zoib_frame *frame, unsigned header_fps)
{
    const size_t width = sizeof frame->pixels[0], height = sizeof frame->pixels / width;
    if (header_fps && printf("YUV4MPEG2 W%zu H%zu F%u:1 Ip A1:1 Cmono XCOLORRANGE=FULL\n",
                             width, height, header_fps) < 0) return 0;
    if (fputs("FRAME\n", stdout) == EOF) return 0;
    uint8_t row[sizeof frame->pixels[0]];
    for (size_t y = 0; y < height; ++y) {
        for (size_t x = 0; x < width; ++x) row[x] = frame->pixels[y][x] * 255;
        if (fwrite(row, 1, width, stdout) != width) return 0;
    }
    return 1;
}

const struct display_format display_formats[] = {
    { "braille", 0, braille },
    { "y4m", 10, y4m },
    {0}
};

const struct display_format *display_format(const char *name)
{
    for (const struct display_format *p = display_formats; p->name; ++p)
        if (!name || !strcmp(name, p->name)) return p;
    return nullptr;
}

/* Streams repeat idle frames and go blank until a complete screen arrives.
 * Snapshots instead report any failure to reconstruct the current frame. */
zoib_result display_render(zoib_display *d, const struct display_format *format)
{
    unsigned fps = format->fps;
    struct zoib_frame frame = {};
    for (int first = 1; ; first = 0) {
        uint64_t start, now;
        zoib_result rc;
        if (fps && (rc = now_ms(&start)) != ZOIB_OK) return rc;
        int changed;
        rc = zoib_display_poll(d, &changed);
        if (rc != ZOIB_OK && !(fps && rc == ZOIB_EBUSY)) return rc;
        if (rc == ZOIB_OK && (first || changed)) {
            rc = zoib_display_frame(d, &frame);
            if (fps && (rc == ZOIB_ESTALE || rc == ZOIB_ENOTSUP)) memset(&frame, 0, sizeof frame);
            else if (rc != ZOIB_OK) return rc;
        }
        if (!format->write(&frame, first ? fps : 0) || fflush(stdout) || ferror(stdout)) {
            if (!fps || errno != EPIPE) return ZOIB_EIO;
            clearerr(stdout); /* Player closed the pipe. */
            return ZOIB_OK;
        }
        if (!fps) return ZOIB_OK;
        rc = now_ms(&now);
        if (rc != ZOIB_OK) return rc;
        uint64_t elapsed = now - start;
        if (elapsed < 1000 / fps) {
            rc = delay_ms(nullptr, 1000 / fps - (unsigned)elapsed);
            if (rc != ZOIB_OK) return rc;
        }
    }
}
