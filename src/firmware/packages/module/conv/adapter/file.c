#include "file.h"

#define DEFAULT_FILE "ROOM.ZIR"
#define SUFFIX ".ZIR"

int room_key(const char *name, uint8_t *key)
{
    return zstem_encode(name, DEFAULT_FILE, SUFFIX, key);
}

int room_filename(const uint8_t *key, char *out)
{
    return zstem_decode(key, DEFAULT_FILE, SUFFIX, out);
}
