#ifndef CONV_FILE_H
#define CONV_FILE_H
#include "zstem.h"

/* The six saved bytes encode the stem only. Zero selects ROOM.ZIR. Names
 * are bare /ZOIB short names. */
enum { ROOM_KEY = ZSTEM_BYTES, ROOM_NAME = 13 };
int room_key(const char *name, uint8_t *key);
int room_filename(const uint8_t *key, char *out);
#endif
