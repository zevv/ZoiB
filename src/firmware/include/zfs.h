#ifndef ZOIB_ZFS_H
#define ZOIB_ZFS_H

#include "zoib_result.h"

typedef enum { ZSD_FS_READ, ZSD_FS_CREATE, ZSD_FS_TRUNCATE } zsd_fs_mode;
enum { ZSD_FS_NAME_SIZE = 13, ZSD_FS_MAX_SIZE = 16 * 1024 * 1024 };

typedef struct {
    char name[ZSD_FS_NAME_SIZE];
    unsigned size;
} zsd_fs_entry;

/* Foreground only. Pass the address of a stable, private client object.
 * A successful start borrows the buffers until poll returns done or error.
 * List owns the card until completion; open retains it through close. Other
 * clients get EBUSY. Only a fresh list/open can recover an idle card. Never
 * use stock SD menus during a transaction. Quarantine lasts until reboot. */
struct zoib_SDFS_v1 {
    /* /ZOIB, regular short names, starting at qualifying index first. */
    zoib_result (*list)(const void *owner, unsigned first, zsd_fs_entry *entries, unsigned capacity);
    /* One 8.3 component. CREATE is exclusive. TRUNCATE is not atomic. */
    zoib_result (*open)(const void *owner, const char *name, zsd_fs_mode mode);
    zoib_result (*read)(const void *owner, unsigned offset, void *dst, unsigned length);
    zoib_result (*write)(const void *owner, const void *src, unsigned length);
    zoib_result (*close)(const void *owner); /* commits a buffered write tail */
    /* Poll regularly. On success done is 0 pending or 1 complete. Only on
     * completion, value receives count, size, bytes transferred or zero. */
    zoib_result (*poll)(const void *owner, unsigned *value, int *done);
};
#endif
