#include "file.h"

#define DEFAULT_FILE "ROOM.WAV"
#define SUFFIX ".WAV"

int room_key(const char *path, uint8_t *key)
{
    if (*path == '/') ++path;
    for (unsigned i = 1; ROOM_DIRECTORY[i]; ++i)
        if (zstem_upper(*path++) != ROOM_DIRECTORY[i]) return 0;
    return zstem_encode(path, DEFAULT_FILE, SUFFIX, key);
}

int room_filename(const uint8_t *key, char *out)
{
    return zstem_decode(key, DEFAULT_FILE, SUFFIX, out);
}
