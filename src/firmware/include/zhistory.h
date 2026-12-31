/* Mono history shared only within the audio graph. No sample ownership
 * crosses the package boundary. */
#ifndef ZHISTORY_H
#define ZHISTORY_H
#include "ztime.h"

#define ZHISTORY_OPTION { .name = "buffer", .help = "", \
    ZMOD_VALUES(0, "A", "B", "C", "D", "E", "F", "G", "H", \
                   "I", "J", "K", "L", "M", "N", "O", "P") }

struct zhistory_view {
    const int32_t *audio;  /* capacity + ZOIA_BLOCK samples */
    unsigned capacity, owner;
    unsigned next, valid;  /* half-open interval [next - valid, next) modulo ring size */
};

struct zhistory_publication {
    ztime_block block;
    unsigned id;
    zhistory_view view;
};

/* Embedded in zeroed Buffer state. Only ZBASE modifies the links and views. */
struct zhistory_writer {
    zhistory_writer *next;
    zhistory_publication slots[2];
};

/* Foreground only. Keep both allocations at fixed addresses until detach. */
zoib_result zhistory_attach(zhistory_writer *w, const int32_t *audio, unsigned capacity);
void zhistory_detach(zhistory_writer *w);
/* After time_enter, write only the spare block starting at next, then publish.
 * Read borrows the preceding publication until this process callback returns.
 * No match (including a gap or duplicate writer) returns null. */
void zhistory_publish(zhistory_writer *w, unsigned id, unsigned next, unsigned valid);
const zhistory_view *zhistory_read(unsigned id);

struct zoib_ZHISTORY_v2 {
    __typeof__(zhistory_attach) *attach;
    __typeof__(zhistory_detach) *detach;
    __typeof__(zhistory_publish) *publish;
    __typeof__(zhistory_read) *read;
};
#endif
