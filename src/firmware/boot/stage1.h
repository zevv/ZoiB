#ifndef ZOIB_STAGE1_H
#define ZOIB_STAGE1_H

#include "zoib.h"

/* ZBX (including its stage0 header) starts at ZOIB_BASE and must fit
 * this partition. Stage0's envelope and its 64 KiB read limit are unchanged. */
#define ZOIB_ZBX_SIZE       0x5000
#define ZOIB_LOAD_ALIGN     32
#define ZOIB_NODE_BYTES     8
#define ZOIB_END           (ZOIB_BASE + ZOIB_CAPACITY)
#define ZOIB_DEBUG_SCRATCH 0x00ee0000 /* R1 debug clients may write up to LOAD_MIN */
#define ZOIB_LOAD_MIN      0x00ef0000 /* package arena ends at ZOIB_BASE */

#ifndef __ASSEMBLER__
#include "zoib_result.h"
#include "../zpk/load.h"

ZOIB_ASSERT(ZOIB_DEBUG_SCRATCH < ZOIB_LOAD_MIN && ZOIB_LOAD_MIN < ZOIB_BASE, zoib_arena_bounds);
ZOIB_ASSERT(ZOIB_HEADER < ZOIB_ZBX_SIZE && ZOIB_BASE + ZOIB_ZBX_SIZE <= ZOIB_END,
            zoib_zbx_bounds);
ZOIB_ASSERT(ZOIB_LOAD_ALIGN == ZPK_ALIGN, zoib_zpk_alignment);

/* Diagnostic states, not return values from the RAM entry point. */
enum class Stage1State {
    Waiting = 0, Active = 1, Reading = 2,
    Empty = -10, ScanFailed = -11,
    AllFailed = -12, GraphError = -13,
};

/* error_stage identifies the failing step; detail is a zoib_result,
 * including defined initializer refusals at BIND. */
enum class ErrorStage : unsigned {
    None, Prefix, Metadata,
    Read, Recheck, Load, Bind,
    Resolve,
};

/* Fixed RAM entry immediately after the ZBX header; runs at most once. */
extern "C" void zoib_stage1_start(void);

extern volatile Stage1State zoib_stage1_status;
extern volatile zoib_result zoib_stage1_scan_result; /* discovery/plan error or OK */
extern volatile unsigned zoib_stage1_discovered;     /* count after complete scan and plan */
extern const struct zpk_platform zoib_package_platform;
extern const zinfo_t zoib_info;
#endif
#endif
