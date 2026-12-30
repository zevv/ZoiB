/* zoib: fixed executable envelope for the 5.41 SD loader. */
#ifndef ZOIB_H
#define ZOIB_H

#define ZOIB_BASE     0x00ff0000
#define ZOIB_CAPACITY 65536
#define ZOIB_MAGIC    0x42494f5a       /* "ZOIB", little-endian */
#define ZOIB_ABI      1
#define ZOIB_HEADER   32

#ifndef __ASSEMBLER__
#include "zoia.h"

struct zoib_header {
    uint32_t magic, abi, length;
    uint8_t build_id[16];
    uint32_t adler;
};
ZOIB_ASSERT(sizeof(struct zoib_header) == ZOIB_HEADER, zoib_header_size);
#endif
#endif
