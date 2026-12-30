#ifndef ZOIB_CLI_FILES_H
#define ZOIB_CLI_FILES_H
#include "../records.hh"

// Own the local bytes. Only the borrowed view crosses the SDK boundary.
struct input_file {
    zoib::storage<uint8_t> bytes;
    size_t size = 0;
    zoib_blob view() const { return {bytes.get(), size}; }
};

zoib_result load(const char *path, size_t limit, input_file *file);
zoib_result save(const char *path, const uint8_t *bytes, size_t size, int exclusive);
#endif
