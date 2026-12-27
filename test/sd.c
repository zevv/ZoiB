/* Runtime SDFS with inline stock callbacks and a deliberately reused volume.
 * cc -std=c11 -DZOIB_HOST -Isrc/shared -Isrc/firmware/include -Isrc/firmware/native \
 *    -Wall -Wextra -Werror test/sd.c -o /tmp/sd-test && /tmp/sd-test
 */
#include <assert.h>
#include <stdlib.h>
#include "zoia.h"
#include "zoia_sd.h"
#include "zfs.h"

static unsigned fw_ipend = 0x8000, fw_portf = 0x100, fw_sd_present, fw_sd_state;
static unsigned fw_fs_busy, fw_fs_dirty, fw_sd_request, fw_sd_watchdog, fw_dma4_irq_status;
static unsigned queue[3], fat[128], fw_fs_ready = 1, fw_sd_cache_lba;
static const unsigned *fw_sd_queue = queue;
static unsigned char cache[512];
static const unsigned char *fw_sd_cache = cache;
static struct fw_volume volume = { .sector_bytes = 512, .cluster_sectors = 1,
    .cluster_count = 64, .fat_sectors = 1, .fat = fat };
static struct fw_volume *fw_sd_volume = &volume;
static struct fw_dir dir = { .cluster = 2 };
static struct fw_file file;
static int init, mounts, unmounts, writes, fail_mount;

static void barrier(void) {}
static unsigned cycles(void) { return 0; }
zoib_result zsd_watch(void) { return ZOIB_OK; }
static void fw_sd_abort(unsigned arg) { assert(!arg); }
static void fw_fs_unmount(void)
{
    assert(!fw_fs_dirty && fw_fs_ready);
    fw_fs_ready = 0;
    ++unmounts;
}
static void fw_sd_init(unsigned a, unsigned b)
{
    assert(a == 1 && b == 3 && !fw_fs_ready && fw_sd_present);
    fw_sd_state = 4;
    ++init;
}
static void fw_fs_mount(void)
{
    assert(fw_sd_state == 4 && !fw_fs_ready);
    fw_fs_ready = !fail_mount;
    ++mounts;
}
static struct fw_dir *fw_root_dir(void) { assert(fw_fs_ready); return &dir; }
static void fw_release_dir(struct fw_dir *p) { assert(p == &dir); }
static void fw_release_file(struct fw_file *p) { assert(p == &file); }
static int fw_fs_resolve(struct fw_dir *p, const char *name, void (*cb)(struct fw_dir *, unsigned))
{
    assert(!strcmp(name, "ZOIB"));
    cb(p, 0);
    return 0;
}
static int fw_fs_short(const char *name) { return !!*name; }
static unsigned fw_cluster_lba(unsigned c) { return c; }
static unsigned fw_next_cluster(unsigned c) { (void)c; return 0x0fffffff; }
static void fw_cache_read(unsigned lba, void (*cb)(void)) { fw_sd_cache_lba = lba; cb(); }
void *fw_alloc(int kind, unsigned n) { assert(kind == 2); return calloc(1, n); }
void fw_free(void *p) { free(p); }
static int fw_fs_create(struct fw_dir *p, const char *name, void (*cb)(struct fw_file *, unsigned))
{
    assert(p == &dir && !strcmp(name, "T.TXT"));
    cb(&file, 0);
    return 0;
}
#define fw_fs_write(f, off, len, data, a, b, c, cb) ((void)(cb), ++writes, 1)
#define fw_fs_read(...) (abort(), 1)
#define fw_fs_truncate(...) (abort(), 1)
#define fw_fs_open(...) (abort(), 1)
#define fw_fs_list(dir, cb) ((void)(cb), abort(), 1)
#include "../src/firmware/boot/fs.c"

static int midi, asset;
static int poll(const void *owner)
{
    int done = -1;
    assert(zsd_fs_poll(owner, NULL, &done) == ZOIB_OK);
    return done;
}

int main(void)
{
    assert(zsd_fs_list(&midi, 0, NULL, 0) == ZOIB_ENOTREADY);
    fw_portf = 0;
    fw_sd_present = 1;
    fw_fs_dirty = 1;
    assert(zsd_fs_list(&asset, 0, NULL, 0) == ZOIB_EBUSY);
    fw_fs_dirty = 0;
    assert(zsd_fs_list(&asset, 0, NULL, 0) == ZOIB_OK);
    assert(zsd_fs_open(&midi, "T.TXT", ZSD_FS_CREATE) == ZOIB_EBUSY);
    int done = -1;
    assert(zsd_fs_poll(&midi, NULL, &done) == ZOIB_ESTALE && done == -1);
    assert(!init && !poll(&asset));
    zsd_recover();
    zsd_recover();
    assert(init == 1 && unmounts == 1 && !mounts);
    assert(!poll(&asset));
    fail_mount = 1;
    zsd_recover();
    assert(zsd_fs_poll(&asset, NULL, &done) == ZOIB_ENOTREADY && done == -1);
    fail_mount = 0;
    assert(zsd_fs_list(&midi, 0, NULL, 0) == ZOIB_OK);
    zsd_recover();
    assert(!poll(&midi));
    zsd_recover();
    assert(!poll(&midi) && poll(&midi));
    assert(init == 2 && mounts == 2 && unmounts == 1);

    /* A warm open needs no recovery. Keep the lease even between operations. */
    assert(zsd_fs_open(&midi, "T.TXT", ZSD_FS_CREATE) == ZOIB_OK);
    assert(!poll(&midi) && !poll(&midi) && poll(&midi));
    assert(zsd_fs_list(&asset, 0, NULL, 0) == ZOIB_EBUSY);
    assert(zsd_fs_close(&asset) == ZOIB_EBUSY);
    assert(zsd_fs_write(&midi, "tail", 4) == ZOIB_OK);
    assert(!poll(&midi) && poll(&midi));
    assert(s.tail == 4 && !writes);
    assert(zsd_fs_close(&midi) == ZOIB_OK);
    /* Remove and remount between polls, restoring all stock pointers/flags. */
    zsd_removed(0);
    assert(zsd_fs_poll(&midi, NULL, &done) == ZOIB_EQUARANTINED);
    assert(zsd_fs_list(&asset, 0, NULL, 0) == ZOIB_EQUARANTINED);
    assert(!writes && init == 2 && mounts == 2);
    fw_free(s.sector);
}
