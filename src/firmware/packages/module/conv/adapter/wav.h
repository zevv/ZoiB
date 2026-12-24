#ifndef CONV_WAV_H
#define CONV_WAV_H
#include "ir.h"
#include "zoib_result.h"

/* Validated view into a complete RIFF file. up/down is the reduced ratio
 * of destination to source rate. No allocation or firmware calls. */
struct wav_pcm {
    const uint8_t *data;
    unsigned frames, width, channels, up, down;
};
int wav_size(unsigned bytes);
zoib_result wav_parse(const void *data, unsigned bytes, struct wav_pcm *pcm);

/* Start with zeroed storage. Until wav_step completes, ir.samples is null.
 * A direct view borrows the file until release. Otherwise the converter owns
 * the result and stops borrowing the file when wav_step completes. */
struct room_wav {
    struct room_ir ir;
    struct wav_converter *converter;
};
zoib_result wav_decode(const void *data, unsigned bytes, struct room_wav *wav);
int wav_step(struct room_wav *wav);
void wav_release(struct room_wav *wav);
#endif
