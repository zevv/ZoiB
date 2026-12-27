/* Runtime SDFS with inline stock callbacks and a deliberately reused volume. */
#include <assert.h>
#include <stdlib.h>
#include "zoia.h"
#include "zoia_sd.h"
#include "zfs.h"
#include "test.h"
#include "stock/sd_busy.h"

static unsigned fw_ipend, fw_portf, fw_sd_present, fw_sd_state;
static unsigned fat[128], fw_fs_ready, fw_sd_cache_lba;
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

/* Stock state at boot: no card, FS ready; fs.c state of a fresh boot. */
static void setup(void *udata)
{
    (void)udata;
    fw_ipend = 0x8000, fw_portf = 0x100, fw_sd_present = 0, fw_sd_state = 0;
    stock_sd_busy_reset();
    fw_fs_ready = 1, fw_sd_cache_lba = 0;
    file = (struct fw_file){0};
    init = mounts = unmounts = writes = fail_mount = 0;
    fw_free(s.sector);
    memset((void *)&s, 0, sizeof s);
    generation = 0;
}

static enum greatest_test_res poll(const void *owner, int want)
{
    int done = -1;
    ASSERT_RC(ZOIB_OK, zsd_fs_poll(owner, NULL, &done));
    ASSERT_EQ_FMT(want, done, "%d");
    PASS();
}

static void insert_card(void) { fw_portf = 0, fw_sd_present = 1; }

/* A present, clean card that is not mounted; asset holds the lease. */
static enum greatest_test_res asset_lease(void)
{
    insert_card();
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&asset, 0, NULL, 0));
    PASS();
}

/* Init, then a mount that fails. */
static enum greatest_test_res failed_mount(void)
{
    CHECK_CALL(asset_lease());
    zsd_recover();
    zsd_recover();
    CHECK_CALL(poll(&asset, 0));
    fail_mount = 1;
    zsd_recover();
    int done = -1;
    ASSERT_RC(ZOIB_ENOTREADY, zsd_fs_poll(&asset, NULL, &done));
    ASSERT_EQ_FMT(-1, done, "%d");
    fail_mount = 0;
    PASS();
}

/* midi retries after the failed mount and completes its list. */
static enum greatest_test_res midi_recovered(void)
{
    CHECK_CALL(failed_mount());
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, 0, NULL, 0));
    zsd_recover();
    CHECK_CALL(poll(&midi, 0));
    zsd_recover();
    CHECK_CALL(poll(&midi, 0));
    CHECK_CALL(poll(&midi, 1));
    PASS();
}

/* A warm open needs no recovery. Keep the lease even between operations. */
static enum greatest_test_res midi_open(void)
{
    CHECK_CALL(midi_recovered());
    ASSERT_RC(ZOIB_OK, zsd_fs_open(&midi, "T.TXT", ZSD_FS_CREATE));
    CHECK_CALL(poll(&midi, 0));
    CHECK_CALL(poll(&midi, 0));
    CHECK_CALL(poll(&midi, 1));
    PASS();
}

static enum greatest_test_res midi_wrote_tail(void)
{
    CHECK_CALL(midi_open());
    ASSERT_RC(ZOIB_OK, zsd_fs_write(&midi, "tail", 4));
    CHECK_CALL(poll(&midi, 0));
    CHECK_CALL(poll(&midi, 1));
    PASS();
}

/* Remove and remount between polls, restoring all stock pointers/flags. */
static enum greatest_test_res removed_after_close(void)
{
    CHECK_CALL(midi_wrote_tail());
    ASSERT_RC(ZOIB_OK, zsd_fs_close(&midi));
    zsd_removed(0);
    int done = -1;
    ASSERT_RC(ZOIB_EQUARANTINED, zsd_fs_poll(&midi, NULL, &done));
    PASS();
}

TEST list_without_card_is_not_ready(void)
{
    ASSERT_RC(ZOIB_ENOTREADY, zsd_fs_list(&midi, 0, NULL, 0));
    PASS();
}

TEST list_on_dirty_fs_is_busy(void)
{
    insert_card();
    fw_fs_dirty = 1;
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_list(&asset, 0, NULL, 0));
    PASS();
}

TEST list_on_clean_card_is_accepted(void)
{
    CHECK_CALL(asset_lease());
    PASS();
}

TEST lease_blocks_open_by_other_owner(void)
{
    CHECK_CALL(asset_lease());
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_open(&midi, "T.TXT", ZSD_FS_CREATE));
    PASS();
}

TEST poll_by_other_owner_is_stale(void)
{
    CHECK_CALL(asset_lease());
    int done = -1;
    ASSERT_RC(ZOIB_ESTALE, zsd_fs_poll(&midi, NULL, &done));
    ASSERT_EQ_FMT(-1, done, "%d");
    PASS();
}

TEST poll_before_recovery_does_not_init(void)
{
    CHECK_CALL(asset_lease());
    ASSERT_EQ_FMT(0, init, "%d");
    CHECK_CALL(poll(&asset, 0));
    PASS();
}

TEST recover_inits_once_per_request(void)
{
    CHECK_CALL(asset_lease());
    zsd_recover();
    zsd_recover();
    ASSERT_EQ_FMT(1, init, "%d");
    ASSERT_EQ_FMT(1, unmounts, "%d");
    ASSERT_EQ_FMT(0, mounts, "%d");
    PASS();
}

TEST poll_after_init_is_pending(void)
{
    CHECK_CALL(asset_lease());
    zsd_recover();
    zsd_recover();
    CHECK_CALL(poll(&asset, 0));
    PASS();
}

TEST failed_mount_is_not_ready(void)
{
    CHECK_CALL(failed_mount());
    PASS();
}

TEST list_after_failed_mount_is_accepted(void)
{
    CHECK_CALL(failed_mount());
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, 0, NULL, 0));
    PASS();
}

TEST retry_after_failed_mount_completes(void)
{
    CHECK_CALL(midi_recovered());
    PASS();
}

TEST retry_inits_and_mounts_without_unmount(void)
{
    CHECK_CALL(midi_recovered());
    ASSERT_EQ_FMT(2, init, "%d");
    ASSERT_EQ_FMT(2, mounts, "%d");
    ASSERT_EQ_FMT(1, unmounts, "%d");
    PASS();
}

TEST warm_open_needs_no_recovery(void)
{
    CHECK_CALL(midi_open());
    PASS();
}

TEST lease_between_operations_blocks_other_list(void)
{
    CHECK_CALL(midi_open());
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_list(&asset, 0, NULL, 0));
    PASS();
}

TEST lease_blocks_close_by_other_owner(void)
{
    CHECK_CALL(midi_open());
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_close(&asset));
    PASS();
}

TEST write_completes(void)
{
    CHECK_CALL(midi_wrote_tail());
    PASS();
}

TEST short_write_stays_in_tail(void)
{
    CHECK_CALL(midi_wrote_tail());
    ASSERT_EQ_FMT(4u, s.tail, "%u");
    ASSERT_EQ_FMT(0, writes, "%d");
    PASS();
}

TEST close_by_owner_is_accepted(void)
{
    CHECK_CALL(midi_wrote_tail());
    ASSERT_RC(ZOIB_OK, zsd_fs_close(&midi));
    PASS();
}

TEST poll_after_removal_is_quarantined(void)
{
    CHECK_CALL(removed_after_close());
    PASS();
}

TEST list_after_removal_is_quarantined(void)
{
    CHECK_CALL(removed_after_close());
    ASSERT_RC(ZOIB_EQUARANTINED, zsd_fs_list(&asset, 0, NULL, 0));
    PASS();
}

TEST removal_does_not_write_or_recover(void)
{
    CHECK_CALL(removed_after_close());
    ASSERT_RC(ZOIB_EQUARANTINED, zsd_fs_list(&asset, 0, NULL, 0));
    ASSERT_EQ_FMT(0, writes, "%d");
    ASSERT_EQ_FMT(2, init, "%d");
    ASSERT_EQ_FMT(2, mounts, "%d");
    PASS();
}

SUITE(lease)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(list_without_card_is_not_ready);
    RUN_TEST(list_on_dirty_fs_is_busy);
    RUN_TEST(list_on_clean_card_is_accepted);
    RUN_TEST(lease_blocks_open_by_other_owner);
    RUN_TEST(poll_by_other_owner_is_stale);
}

SUITE(recovery)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(poll_before_recovery_does_not_init);
    RUN_TEST(recover_inits_once_per_request);
    RUN_TEST(poll_after_init_is_pending);
    RUN_TEST(failed_mount_is_not_ready);
    RUN_TEST(list_after_failed_mount_is_accepted);
    RUN_TEST(retry_after_failed_mount_completes);
    RUN_TEST(retry_inits_and_mounts_without_unmount);
}

SUITE(file_ops)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(warm_open_needs_no_recovery);
    RUN_TEST(lease_between_operations_blocks_other_list);
    RUN_TEST(lease_blocks_close_by_other_owner);
    RUN_TEST(write_completes);
    RUN_TEST(short_write_stays_in_tail);
    RUN_TEST(close_by_owner_is_accepted);
}

SUITE(removal)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(poll_after_removal_is_quarantined);
    RUN_TEST(list_after_removal_is_quarantined);
    RUN_TEST(removal_does_not_write_or_recover);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(lease);
    RUN_SUITE(recovery);
    RUN_SUITE(file_ops);
    RUN_SUITE(removal);
    GREATEST_MAIN_END();
}
