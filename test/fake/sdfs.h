/* Fake SDFS v2: /ZOIB is fake_sdfs.dir, all regular files with valid names.
 * Every call starts one job for its client. poll answers pending
 * fake_sdfs.pending times, then completes the job: list with the entries
 * from index first that match the suffix, in directory order; open with the
 * file size; read and write with the bytes moved; close and remove with
 * zero. Remove keeps the entry and opens no file. One file
 * is open at a time and its bytes are fake_sdfs.data, at most
 * FAKE_SDFS_BYTES. Names match exactly, not without case as stock does. */
#ifndef TEST_FAKE_SDFS_H
#define TEST_FAKE_SDFS_H
#include <stdint.h>
#include <string.h>
#include "zfs.h"

enum { FAKE_SDFS_ENTRIES = 300, FAKE_SDFS_BYTES = 32768 };
enum fake_sdfs_job { FAKE_SDFS_IDLE, FAKE_SDFS_LIST, FAKE_SDFS_OPEN, FAKE_SDFS_MOVE, FAKE_SDFS_CLOSE };
static struct {
    zsd_fs_entry dir[FAKE_SDFS_ENTRIES];
    unsigned count;             /* entries in dir */
    zoib_result start_rc, poll_rc; /* of the next job start, of its completion */
    int pending;                /* polls that answer done = 0 */
    const void *owner;          /* client of the running job, or 0 */
    enum fake_sdfs_job job;
    unsigned value;             /* completion value of open, read and write */
    zsd_fs_entry *entries;
    unsigned first, capacity;
    char suffix[ZNAME_SIZE];    /* of the last list */
    zsd_fs_entry *file;         /* the open file, or 0 */
    zsd_fs_mode mode;
    uint8_t data[FAKE_SDFS_BYTES];
    int lists, polls, files;    /* files: open, read, write and close calls */
} fake_sdfs;

static zsd_fs_entry *fake_sdfs_add(const char *name)
{
    zsd_fs_entry *e = &fake_sdfs.dir[fake_sdfs.count++];
    unsigned n = 0;
    while (name[n] && n < sizeof e->name - 1) e->name[n] = name[n], ++n;
    e->name[n] = 0;
    e->size = 0;
    return e;
}

static zsd_fs_entry *fake_sdfs_find(const char *name)
{
    for (unsigned i = 0; i < fake_sdfs.count; ++i)
        if (!strcmp(fake_sdfs.dir[i].name, name)) return &fake_sdfs.dir[i];
    return 0;
}

/* Start a job unless one runs or the test refuses it. */
static zoib_result fake_sdfs_start(const void *owner, enum fake_sdfs_job job, unsigned value)
{
    if (fake_sdfs.owner) return ZOIB_EBUSY;
    if (fake_sdfs.start_rc != ZOIB_OK) return fake_sdfs.start_rc;
    fake_sdfs.owner = owner;
    fake_sdfs.job = job;
    fake_sdfs.value = value;
    return ZOIB_OK;
}

static zoib_result fake_sdfs_list(const void *owner, const char *suffix, unsigned first,
                                  zsd_fs_entry *entries, unsigned capacity)
{
    ++fake_sdfs.lists;
    strcpy(fake_sdfs.suffix, suffix ? suffix : "");
    fake_sdfs.entries = entries;
    fake_sdfs.first = first;
    fake_sdfs.capacity = capacity;
    return fake_sdfs_start(owner, FAKE_SDFS_LIST, 0);
}

/* As the stock scan: fill up to capacity, count up to capacity. */
static unsigned fake_sdfs_scan(void)
{
    unsigned n = 0, skip = fake_sdfs.first;
    for (unsigned i = 0; i < fake_sdfs.count && n < fake_sdfs.capacity; ++i) {
        const zsd_fs_entry *e = &fake_sdfs.dir[i];
        if (!zname_suffix(e->name, zname_length(e->name), fake_sdfs.suffix)) continue;
        if (skip) --skip;
        else fake_sdfs.entries[n++] = *e;
    }
    return n;
}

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
    *value = fake_sdfs.job == FAKE_SDFS_LIST ? fake_sdfs_scan() : fake_sdfs.value;
    *done = 1;
    return ZOIB_OK;
}

static zoib_result fake_sdfs_open(const void *owner, const char *name, zsd_fs_mode mode)
{
    ++fake_sdfs.files;
    zsd_fs_entry *e = fake_sdfs_find(name);
    if ((mode == ZSD_FS_READ || mode == ZSD_FS_REMOVE) && !e) return ZOIB_ENOENT;
    if (mode == ZSD_FS_REMOVE) return fake_sdfs_start(owner, FAKE_SDFS_CLOSE, 0);
    if (mode == ZSD_FS_CREATE && e) return ZOIB_EEXIST;
    zoib_result rc = fake_sdfs_start(owner, FAKE_SDFS_OPEN, mode == ZSD_FS_READ ? e->size : 0);
    if (rc != ZOIB_OK) return rc;
    if (!e) e = fake_sdfs_add(name);
    if (mode != ZSD_FS_READ) e->size = 0;
    fake_sdfs.file = e;
    fake_sdfs.mode = mode;
    return ZOIB_OK;
}

static zoib_result fake_sdfs_read(const void *owner, unsigned offset, void *dst, unsigned length)
{
    ++fake_sdfs.files;
    if (!fake_sdfs.file || offset > fake_sdfs.file->size) return ZOIB_EINVAL;
    if (length > fake_sdfs.file->size - offset) length = fake_sdfs.file->size - offset;
    zoib_result rc = fake_sdfs_start(owner, FAKE_SDFS_MOVE, length);
    if (rc == ZOIB_OK) memcpy(dst, fake_sdfs.data + offset, length);
    return rc;
}

/* Appends at the end of the file. */
static zoib_result fake_sdfs_write(const void *owner, const void *src, unsigned length)
{
    ++fake_sdfs.files;
    if (!fake_sdfs.file || fake_sdfs.mode == ZSD_FS_READ) return ZOIB_EINVAL;
    if (length > FAKE_SDFS_BYTES - fake_sdfs.file->size) return ZOIB_ELIMIT;
    zoib_result rc = fake_sdfs_start(owner, FAKE_SDFS_MOVE, length);
    if (rc == ZOIB_OK) {
        memcpy(fake_sdfs.data + fake_sdfs.file->size, src, length);
        fake_sdfs.file->size += length;
    }
    return rc;
}

static zoib_result fake_sdfs_close(const void *owner)
{
    ++fake_sdfs.files;
    if (!fake_sdfs.file) return ZOIB_EINVAL;
    zoib_result rc = fake_sdfs_start(owner, FAKE_SDFS_CLOSE, 0);
    if (rc == ZOIB_OK) fake_sdfs.file = 0;
    return rc;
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
