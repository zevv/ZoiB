/* Bounded RIFF parsing. The file may be unaligned, including the data
 * following an odd-length metadata chunk. Never cast it to a C header. */
#include "wav.h"
#include "zdiv.h"

enum { SECONDS = ROOM_FRAMES / ROOM_RATE, MAX_RATE = 192000, MAX_CHUNKS = 1024 };

int wav_size(unsigned bytes)
{
    return bytes >= 45 && bytes <= SECONDS*MAX_RATE*8 + 65536;
}

static unsigned le16(const uint8_t *p) { return p[0] | p[1]<<8; }
static unsigned le32(const uint8_t *p) { return le16(p) | le16(p+2)<<16; }

/* Reduced ratios for the rates accepted by the 5.41 sampler. */
static const struct { unsigned rate, up, down; } rates[] = {
    {8000, 6, 1}, {16000, 3, 1}, {24000, 2, 1}, {32000, 3, 2},
    {44100, 160, 147}, {48000, 1, 1}, {96000, 1, 2}, {MAX_RATE, 1, 4}
};

static int integer_pcm(const uint8_t *fmt, unsigned n)
{
    if (n < 16) return 0;
    if (le16(fmt) == 1) return n == 16 || (n == 18 && !le16(fmt+16));
    /* WAVE_FORMAT_EXTENSIBLE with the PCM subtype and left-aligned bits. */
    if (le16(fmt) != 0xfffe || n != 40 || le16(fmt+16) != 22 ||
        !le16(fmt+18) || le16(fmt+18) > le16(fmt+14)) return 0;
    return le32(fmt+24) == 1 && le32(fmt+28) == 0x00100000 &&
           le32(fmt+32) == 0xaa000080 && le32(fmt+36) == 0x719b3800;
}

zoib_result wav_parse(const void *data, unsigned bytes, struct wav_pcm *out)
{
    const uint8_t *p = data, *fmt = 0, *pcm = 0;
    if (!wav_size(bytes) || le32(p) != 0x46464952 || le32(p+4) != bytes-8 ||
        le32(p+8) != 0x45564157) return ZOIB_EBADMSG;
    /* Bound work even for a file full of zero-length chunks. */
    unsigned size = 0, chunks = 0;
    for (unsigned i = 12; i < bytes;) {
        if (++chunks > MAX_CHUNKS || bytes-i < 8) return ZOIB_EBADMSG;
        unsigned tag = le32(p+i), n = le32(p+i+4);
        i += 8;
        if (n > bytes-i) return ZOIB_EBADMSG;
        if (tag == 0x20746d66) { /* fmt */
            if (fmt || !integer_pcm(p+i, n)) return ZOIB_EBADMSG;
            fmt = p+i;
        } else if (tag == 0x61746164) { /* data */
            if (pcm || !n) return ZOIB_EBADMSG;
            pcm = p+i;
            size = n;
        }
        i += n;
        /* Some writers omit the pad on the very last odd-sized chunk. */
        if (i < bytes) i += n & 1;
    }
    if (!fmt || !pcm) return ZOIB_EBADMSG;
    unsigned channels = le16(fmt+2), rate = le32(fmt+4), bits = le16(fmt+14);
    unsigned stride = channels * (bits >> 3);
    if ((channels != 1 && channels != 2) || !bits || bits > 32 || (bits & 7) ||
        le16(fmt+12) != stride || le32(fmt+8) != rate*stride) return ZOIB_EBADMSG;
    unsigned i = 0;
    while (i < sizeof rates / sizeof rates[0] && rates[i].rate != rate) ++i;
    if (i == sizeof rates / sizeof rates[0]) return ZOIB_EBADMSG;
    unsigned frames = zudiv(size, stride);
    if (frames*stride != size || frames > rate*SECONDS) return ZOIB_EBADMSG;
    *out = (struct wav_pcm){pcm, frames, bits >> 3, channels, rates[i].up, rates[i].down};
    return ZOIB_OK;
}
