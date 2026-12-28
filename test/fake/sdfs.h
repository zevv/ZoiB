/* Fake SDFS v2: /ZOIB is fake_sdfs.dir, all regular files with valid names.
 * list takes the client, poll answers pending fake_sdfs.pending times, then
 * completes with the entries that match the suffix, in directory order. */
#ifndef TEST_FAKE_SDFS_H
#define TEST_FAKE_SDFS_H
#include <string.h>
#include "zfs.h"

enum { FAKE_SDFS_ENTRIES = 300 };
static struct {
    zsd_fs_entry dir[FAKE_SDFS_ENTRIES];
    unsigned count;             /* entries in dir */
    zoib_result list_rc, poll_rc;
    int pending;                /* polls that answer done = 0 */
    const void *owner;          /* client of the running list, or 0 */
    zsd_fs_entry *entries;
    unsigned capacity;
    char suffix[ZSD_FS_NAME_SIZE];  /* of the last list */
    int lists, polls, files;    /* files: open, read, write and close calls */
} fake_sdfs;

static void fake_sdfs_add(const char *name)
{
    zsd_fs_entry *e = &fake_sdfs.dir[fake_sdfs.count++];
    unsigned n = 0;
    while (name[n] && n < sizeof e->name - 1) e->name[n] = name[n], ++n;
    e->name[n] = 0;
    e->size = 0;
}

static zoib_result fake_sdfs_list(const void *owner, const char *suffix, unsigned first,
                                  zsd_fs_entry *entries, unsigned capacity)
{
    ++fake_sdfs.lists;
    if (first || fake_sdfs.owner) return ZOIB_EINVAL;
    strcpy(fake_sdfs.suffix, suffix ? suffix : "");
    if (fake_sdfs.list_rc != ZOIB_OK) return fake_sdfs.list_rc;
    fake_sdfs.owner = owner;
    fake_sdfs.entries = entries;
    fake_sdfs.capacity = capacity;
    return ZOIB_OK;
}

/* As the stock scan: fill up to capacity, count up to capacity. */
static zoib_result fake_sdfs_poll(const void *owner, unsigned *value, int *done)
{
    ++fake_sdfs.polls;
    if (!fake_sdfs.owner || owner != fake_sdfs.owner) return ZOIB_ESTALE;
    if (fake_sdfs.pending > 0) {
        --fake_sdfs.pending;
        *done = 0;
        return ZOIB_OK;
    }
    fake_sdfs.owner = 0;
    if (fake_sdfs.poll_rc != ZOIB_OK) return fake_sdfs.poll_rc;
    unsigned n = 0;
    for (unsigned i = 0; i < fake_sdfs.count && n < fake_sdfs.capacity; ++i) {
        const zsd_fs_entry *e = &fake_sdfs.dir[i];
        if (zname_suffix(e->name, zname_length(e->name), fake_sdfs.suffix)) fake_sdfs.entries[n++] = *e;
    }
    *value = n;
    *done = 1;
    return ZOIB_OK;
}

static zoib_result fake_sdfs_open(const void *owner, const char *name, zsd_fs_mode mode)
{
    (void)owner; (void)name; (void)mode;
    ++fake_sdfs.files;
    return ZOIB_ENOTSUP;
}

static zoib_result fake_sdfs_read(const void *owner, unsigned offset, void *dst, unsigned length)
{
    (void)owner; (void)offset; (void)dst; (void)length;
    ++fake_sdfs.files;
    return ZOIB_ENOTSUP;
}

static zoib_result fake_sdfs_write(const void *owner, const void *src, unsigned length)
{
    (void)owner; (void)src; (void)length;
    ++fake_sdfs.files;
    return ZOIB_ENOTSUP;
}

static zoib_result fake_sdfs_close(const void *owner)
{
    (void)owner;
    ++fake_sdfs.files;
    return ZOIB_ENOTSUP;
}

static const struct zoib_SDFS_v2 fake_sdfs_api = {
    .list = fake_sdfs_list, .open = fake_sdfs_open, .read = fake_sdfs_read,
    .write = fake_sdfs_write, .close = fake_sdfs_close, .poll = fake_sdfs_poll,
};

/* Empty /ZOIB, idle card, every call succeeds. */
static void fake_sdfs_reset(void)
{
    memset(&fake_sdfs, 0, sizeof fake_sdfs);
}

#endif
