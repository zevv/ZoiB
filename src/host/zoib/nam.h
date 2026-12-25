#ifndef ZOIB_CLI_NAM_H
#define ZOIB_CLI_NAM_H
#include <stddef.h>
#include <stdint.h>

enum { NAM_INPUT_LIMIT = 4*1024*1024, NAM_PARAMS = 1871 };
struct nam_output {
    uint8_t bytes[5844];
    double snr;
    unsigned clips;
};
/* Return NULL on success, otherwise a diagnostic. Input is a bounded file. */
const char *nam_filename(const char *name);
const char *nam_compile(const uint8_t *input, size_t size, struct nam_output *out);
struct model;
const char *nam_decode(const uint8_t *input, size_t size, const struct model *shape, double weights[NAM_PARAMS]);
#endif
