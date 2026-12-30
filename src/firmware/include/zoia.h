/* zoia.h: firmware structures of ZOIA 5.41, as far as zoib uses them.
 *
 * Confidence: "confirmed" = read from the image, "probable" = inferred.
 * Offsets not listed are not known. Do not write fields that are not known.
 *
 * ABI (VisualDSP++ style, confirmed against bfin-elf-gcc 14.2, see README):
 * arguments R0, R1, R2, then the stack from [SP+12]; return in R0 (64 bit in
 * R0:R1); struct return through P0; callee saves R4-R7, P3-P5, FP; L0-L3
 * are 0 at each call; LC/LT/LB are scratch. The vendor `double` is 32 bit:
 * never pass `double` to a firmware function (variadic ones included).
 */
#ifndef ZOIB_ZOIA_H
#define ZOIB_ZOIA_H

#include "ztypes.h"

typedef const zdesc_t *(*zdesc_get_fn)(void);

/* "Edit Module" state at 0x0106caa4 (fw_module_edit writes it; confirmed). */
typedef struct {
    const zdesc_t *tmpl;    /* +00 the template that the screen shows */
    zinst_t *inst;          /* +04 the instance, 0 before creation */
    uint16_t key;           /* +08 */
    uint8_t editing;        /* +0a 1 while a row value is being changed */
    uint8_t u0b;
    uint16_t row;           /* +0c cursor row; option index = row - 3 */
    uint16_t rows;          /* +0e nopts + 3 (stock edit draw, 0x35370) */
    uint8_t created;        /* +10 1 when fw_module_edit created the instance */
} zedit_t;

/* Placement attributes for build/place.py.
 * ZFAST: L1 code. Only a section that the source marks goes to L1; with no
 * free L1 fragment the build stops.
 * ZGROUP(g): the functions of group g stay together in one fragment (for
 * example a process loop and its helpers). */
#define ZFAST       __attribute__((section(".l1.text")))
#define ZGROUP(g)   __attribute__((section(".text.zgroup." g)))

/* Build record (lib/zinfo.cc), 64 bytes. magic and version come from the
 * compiler; build/mkimage.py writes base_sha256 and build_id. */
#define ZINFO_MAGIC     "ZOIBFW1"
typedef struct {
    char magic[8];              /* "ZOIBFW1\0" */
    char version[8];            /* four-digit stock firmware version */
    uint8_t base_sha256[32];    /* sha256 of the vendor image */
    uint8_t build_id[16];       /* sha256 of the output with this field zero, first 16 bytes */
} zinfo_t;
ZOIB_ASSERT(sizeof(zinfo_t) == 64, zinfo_size);

#ifdef ZOIB_HOST
#include "zhost_fw.h"
#else
struct ztransfer_stream;
#include "zoia_sd.h"
extern "C" {
#include "fwsyms.h"
}
#include "zhook.h"
#endif

#endif
