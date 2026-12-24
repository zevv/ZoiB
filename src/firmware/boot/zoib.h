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

#ifndef ZOIB_HOST
/* SDRAM uses a write-through data cache. Serialize the stores and discard
 * stale instruction lines before fetching the newly written code. */
static inline void zoib_sync_code(uint32_t addr, unsigned n)
{
    uint32_t line;

    __asm__ volatile ("ssync;" : : : "memory");
    for (line = addr & ~31u; line < addr + n; line += 32) {
        __asm__ volatile ("iflush [%0];" : : "a"(line) : "memory");
    }
    __asm__ volatile ("ssync; csync;" : : : "memory");
}
#endif
#endif
#endif
