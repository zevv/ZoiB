#ifndef ZOIB_ZFS_H
#define ZOIB_ZFS_H

#include "zoib_result.h"
#include "zname.h"

typedef enum { ZSD_FS_READ, ZSD_FS_CREATE, ZSD_FS_TRUNCATE, ZSD_FS_REMOVE } zsd_fs_mode;

typedef struct {
    char name[ZNAME_SIZE];
    unsigned size;
} zsd_fs_entry;

/* Foreground only. Pass the address of a stable, private client object.
 * A successful start borrows the buffers until poll returns done or error.
 * List owns the card until completion; open retains it through close. Other
 * clients get EBUSY. Only a fresh list/open can recover an idle card. Never
 * use stock SD menus during a transaction. Quarantine lasts until reboot.
 * Names follow zname.h. For CREATE and TRUNCATE, a name that stock
 * fw_fs_short accepts must be 8.3 with an extension, else ZOIB_EINVAL;
 * another name is created as a long name.
 * TRUNCATE replaces one regular file whose display name equals the name
 * without case; another match is ZOIB_EEXIST. ZOIB_EDIRFULL: stock create
 * cannot put the entry safely into /ZOIB. REMOVE deletes one regular file
 * whose display name equals the name without case, ZOIB_ENOENT if absent;
 * another match is ZOIB_EEXIST. It does not retain the card. */
struct zoib_SDFS_v2 {
    /* Regular files of /ZOIB in stock order, from the qualifying index
     * first. Omits directories, deleted slots and names outside zname_ok.
     * suffix: tail filter without ASCII case, copied at start; null for all. */
    zoib_result (*list)(const void *owner, const char *suffix, unsigned first,
                        zsd_fs_entry *entries, unsigned capacity);
    /* READ matches the display name without ASCII case: ZOIB_ENOENT if
     * absent or not a regular file. A name of ZNAME_SIZE bytes or more
     * is ZOIB_ELIMIT, another invalid name ZOIB_EINVAL. CREATE is exclusive.
     * TRUNCATE and REMOVE are not atomic. */
    zoib_result (*open)(const void *owner, const char *name, zsd_fs_mode mode);
    zoib_result (*read)(const void *owner, unsigned offset, void *dst, unsigned length);
    zoib_result (*write)(const void *owner, const void *src, unsigned length);
    zoib_result (*close)(const void *owner); /* commits a buffered write tail */
    /* Poll regularly. On success done is 0 pending or 1 complete. Only on
     * completion, value receives count, size, bytes transferred or zero. */
    zoib_result (*poll)(const void *owner, unsigned *value, int *done);
};
#endif
