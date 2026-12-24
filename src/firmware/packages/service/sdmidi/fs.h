#ifndef ZSD_FS_H
#define ZSD_FS_H

#include "zoib_result.h"

/* Stock 5.41 only. Single foreground caller; keep SD menus/remount/format
 * excluded from start through completion and while a file is open. Insert a
 * valid FAT32 card before ordinary boot; this backend does not power up, mount,
 * or recover a card. Poll regularly (well under one second between polls).
 * Never call from IRQ or unload after quarantine.
 */
typedef enum { ZSD_FS_READ, ZSD_FS_CREATE, ZSD_FS_TRUNCATE } zsd_fs_mode;

enum { ZSD_FS_NAME_SIZE = 13, ZSD_FS_MAX_SIZE = 16 * 1024 * 1024 };

typedef struct {
    char name[ZSD_FS_NAME_SIZE]; /* NUL-terminated short name */
    unsigned size;
} zsd_fs_entry;

/* Same checks as a fresh open, without starting an operation or reserving SD. */
zoib_result zsd_fs_ready(void);

/* A start returning ZOIB_OK accepts the operation, even if stock completes
 * inline. Poll once per foreground tick until completion. On ZOIB_OK, the
 * required done output is 0 for pending or 1 for complete. On completion,
 * optional value receives the list count, open size, transferred byte count,
 * or zero for close. Pending leaves value unchanged; an error leaves both
 * outputs unchanged. Keep caller buffers unchanged and alive until terminal.
 * Stock/DMA never owns caller buffers. No cancel/reset; quarantine persists
 * until reboot.
 */
zoib_result zsd_fs_poll(unsigned *value, int *done);

/* Resolve fixed /ZOIB and return up to capacity visible short regular files
 * starting at qualifying index first. Capacity 0 checks /ZOIB existence.
 */
zoib_result zsd_fs_list(unsigned first, zsd_fs_entry *entries, unsigned capacity);

/* Name is a single ASCII 8.3 filename, matched without case. CREATE refuses
 * existing names; TRUNCATE creates or empties an existing writable file
 * before writing (not atomic). Creating a new file requires an extension.
 * No directory creation or arbitrary path lookup. Open/write size is limited
 * by the stock worker's float-to-sector arithmetic;
 * open's directory validation scans at most 128 sectors.
 */
zoib_result zsd_fs_open(const char *name, zsd_fs_mode mode);
zoib_result zsd_fs_read(unsigned offset, void *dst, unsigned length); /* clips at EOF */
zoib_result zsd_fs_write(const void *src, unsigned length); /* sequential, tail buffered */
zoib_result zsd_fs_close(void); /* commits a write tail and releases the handle */

#endif
