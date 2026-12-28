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
static struct fw_file rfile;  /* stock READ open */
static void fw_release_file(struct fw_file *p) { assert(p == &file || p == &rfile); }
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
#define fw_fs_truncate(...) (abort(), 1)

/* /ZOIB: one directory sector at LBA 2 (cluster 2). Each entry has its
 * display name for the stock parser and its short slot in cache[]. */
static struct dirent { const char *name; unsigned is_dir; } dirents[16];
static unsigned ndir, opens;

static void add_entry(const char *display, const char *short11, unsigned attr,
                      unsigned size, unsigned cluster)
{
    unsigned char *e = cache + 32 * ndir;
    memcpy(e, short11, 11);
    e[11] = attr;
    e[20] = cluster >> 16, e[21] = cluster >> 24;
    e[26] = cluster, e[27] = cluster >> 8;
    for (unsigned i = 0; i < 4; ++i) e[28 + i] = size >> (8 * i);
    dirents[ndir++] = (struct dirent){ display, (attr & 0x10) != 0 };
}

static int same_text(const char *a, const char *b)
{
    while (*a && zname_upper(*a) == zname_upper(*b)) ++a, ++b;
    return zname_upper(*a) == zname_upper(*b);
}

static unsigned slot_value(const unsigned char *e, unsigned at, unsigned n)
{
    unsigned v = 0;
    while (n--) v = v << 8 | e[at + n];
    return v;
}

static int fw_fs_list(struct fw_dir *p, fw_list_cb cb)
{
    assert(p == &dir);
    struct fw_entry **list = calloc(ndir ? ndir : 1, sizeof *list);
    for (unsigned i = 0; i < ndir; ++i) {
        const unsigned char *e = cache + 32 * i;
        struct fw_entry *f = list[i] = calloc(1, sizeof *f);
        f->name = malloc(strlen(dirents[i].name) + 1);
        strcpy(f->name, dirents[i].name);
        memcpy(f->short_name, e, 11);
        f->is_dir = dirents[i].is_dir;
        f->size = slot_value(e, 28, 4);
    }
    cb(list, ndir, 0);
    return 0;
}

/* As stock: the display name without ASCII case, directories included,
 * the last match wins; status 3 and no file if absent. */
static int fw_fs_open(struct fw_dir *p, const char *name, void (*cb)(struct fw_file *, unsigned))
{
    int found = -1;
    assert(p == &dir);
    ++opens;
    for (unsigned i = 0; i < ndir; ++i)
        if (same_text(dirents[i].name, name)) found = (int)i;
    if (found < 0) {
        cb(0, 3);
        return 0;
    }
    const unsigned char *e = cache + 32 * found;
    rfile = (struct fw_file){ .lba = 2, .slot = (unsigned)found, .size = slot_value(e, 28, 4),
        .cluster = slot_value(e, 20, 2) << 16 | slot_value(e, 26, 2) };
    cb(&rfile, 0);
    return 0;
}

/* Each sector of a file holds its cluster number in every byte. */
static int fw_fs_read(struct fw_file *f, unsigned off, unsigned len, unsigned char *buf,
                      int a, int b, int c, void (*cb)(unsigned))
{
    (void)off; (void)a; (void)b; (void)c;
    assert(f == &rfile && len == 512);
    memset(buf, (int)f->cluster, len);
    cb(0);
    return 0;
}
#include "../src/firmware/boot/fs.c"

static int midi, asset;

/* Stock state at boot: no card, FS ready; fs.c state of a fresh boot. */
static void setup(void *udata)
{
    (void)udata;
    fw_ipend = 0x8000, fw_portf = 0x100, fw_sd_present = 0, fw_sd_state = 0;
    stock_sd_busy_reset();
    fw_fs_ready = 1, fw_sd_cache_lba = 0;
    file = rfile = (struct fw_file){0};
    memset(cache, 0, sizeof cache);
    ndir = opens = 0;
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
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&asset, NULL, 0, NULL, 0));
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
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, NULL, 0, NULL, 0));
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
    ASSERT_RC(ZOIB_ENOTREADY, zsd_fs_list(&midi, NULL, 0, NULL, 0));
    PASS();
}

TEST list_on_dirty_fs_is_busy(void)
{
    insert_card();
    fw_fs_dirty = 1;
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_list(&asset, NULL, 0, NULL, 0));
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
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, NULL, 0, NULL, 0));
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
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_list(&asset, NULL, 0, NULL, 0));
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
    ASSERT_RC(ZOIB_EQUARANTINED, zsd_fs_list(&asset, NULL, 0, NULL, 0));
    PASS();
}

TEST removal_does_not_write_or_recover(void)
{
    CHECK_CALL(removed_after_close());
    ASSERT_RC(ZOIB_EQUARANTINED, zsd_fs_list(&asset, NULL, 0, NULL, 0));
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

/* Long names (SDFS v2). A warm card; midi has no lease. */

static void long_dir(void)
{
    add_entry("Long File Name.ZIR", "LONGFI~1ZIR", 0x20, 100, 5);
    add_entry("SUB", "SUB        ", 0x10, 0, 6);
    add_entry("Orphan.ZIR", "\xe5RPHAN  ZIR", 0x20, 10, 7);
    add_entry("caf\xe9.ZIR", "CAF~1   ZIR", 0x20, 10, 8);
    add_entry("A.TXT", "A       TXT", 0x21, 3, 9);
}

/* Poll until done or an error. */
static zoib_result run(const void *owner, unsigned *value)
{
    for (int i = 0; i < 50; ++i) {
        int done = 0;
        zoib_result r = zsd_fs_poll(owner, value, &done);
        if (r != ZOIB_OK || done) return r;
    }
    return ZOIB_ETIMEDOUT;
}

static enum greatest_test_res list_into(const char *suffix, unsigned first, unsigned want,
                                       zsd_fs_entry *out)
{
    unsigned n = 99;
    CHECK_CALL(midi_recovered());
    long_dir();
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, suffix, first, out, 4));
    ASSERT_RC(ZOIB_OK, run(&midi, &n));
    ASSERT_EQ_FMT(want, n, "%u");
    PASS();
}

static enum greatest_test_res open_read(const char *name, zoib_result want)
{
    unsigned size = 0;
    CHECK_CALL(midi_recovered());
    long_dir();
    ASSERT_RC(ZOIB_OK, zsd_fs_open(&midi, name, ZSD_FS_READ));
    ASSERT_RC(want, run(&midi, &size));
    PASS();
}

TEST list_shows_long_names_of_regular_files(void)
{
    zsd_fs_entry out[4];
    CHECK_CALL(list_into(NULL, 0, 2, out));
    ASSERT_STR_EQ("Long File Name.ZIR", out[0].name);
    ASSERT_EQ_FMT(100u, out[0].size, "%u");
    ASSERT_STR_EQ("A.TXT", out[1].name);
    PASS();
}

TEST list_filters_suffix_without_case(void)
{
    zsd_fs_entry out[4];
    CHECK_CALL(list_into(".zir", 0, 1, out));
    ASSERT_STR_EQ("Long File Name.ZIR", out[0].name);
    PASS();
}

TEST list_first_counts_listed_files(void)
{
    zsd_fs_entry out[4];
    CHECK_CALL(list_into(NULL, 1, 1, out));
    ASSERT_STR_EQ("A.TXT", out[0].name);
    PASS();
}

TEST list_rejects_long_suffix(void)
{
    char suffix[ZSD_FS_NAME_SIZE + 1];
    zsd_fs_entry out[1];
    memset(suffix, 'Z', ZSD_FS_NAME_SIZE);
    suffix[ZSD_FS_NAME_SIZE] = 0;
    CHECK_CALL(midi_recovered());
    ASSERT_RC(ZOIB_EINVAL, zsd_fs_list(&midi, suffix, 0, out, 1));
    PASS();
}

TEST read_opens_long_name_without_case(void)
{
    unsigned char buf[4] = {0};
    unsigned n = 0;
    CHECK_CALL(open_read("long file NAME.zir", ZOIB_OK));
    ASSERT_EQ_FMT(100u, s.transferred, "%u");
    ASSERT_RC(ZOIB_OK, zsd_fs_read(&midi, 0, buf, sizeof buf));
    ASSERT_RC(ZOIB_OK, run(&midi, &n));
    ASSERT_EQ_FMT(4u, n, "%u");
    ASSERT_EQ_FMT(5, buf[3], "%d");
    PASS();
}

TEST read_opens_read_only_file(void)
{
    CHECK_CALL(open_read("A.TXT", ZOIB_OK));
    PASS();
}

TEST read_of_absent_name_is_not_found(void)
{
    CHECK_CALL(open_read("B.TXT", ZOIB_ENOENT));
    ASSERT_EQ(0, s.file != 0);
    PASS();
}

TEST read_of_directory_is_not_found(void)
{
    CHECK_CALL(open_read("sub", ZOIB_ENOENT));
    ASSERT_EQ(0, s.file != 0);
    PASS();
}

TEST read_of_deleted_slot_is_not_found(void)
{
    CHECK_CALL(open_read("Orphan.ZIR", ZOIB_ENOENT));
    PASS();
}

TEST read_of_dotdot_is_invalid(void)
{
    CHECK_CALL(midi_recovered());
    ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, "..", ZSD_FS_READ));
    ASSERT_EQ(0, opens);
    PASS();
}

TEST read_of_63_bytes_reaches_stock(void)
{
    char name[ZSD_FS_NAME_SIZE];
    memset(name, 'N', ZSD_FS_NAME_SIZE - 1);
    name[ZSD_FS_NAME_SIZE - 1] = 0;
    CHECK_CALL(open_read(name, ZOIB_ENOENT));
    ASSERT_EQ(1, opens);
    PASS();
}

TEST read_of_64_bytes_is_too_long(void)
{
    char name[ZSD_FS_NAME_SIZE + 1];
    memset(name, 'N', ZSD_FS_NAME_SIZE);
    name[ZSD_FS_NAME_SIZE] = 0;
    CHECK_CALL(midi_recovered());
    ASSERT_RC(ZOIB_ELIMIT, zsd_fs_open(&midi, name, ZSD_FS_READ));
    PASS();
}

TEST read_rejects_names_outside_the_rule(void)
{
    static const char *const bad[] = { "", ".ZIR", "A.ZIR ", "A*.ZIR", "A/B", "A\\B",
        "A:B", "A?B", "A\"B", "A<B", "A>B", "A|B", "caf\xe9", "A\x7f", "A\tB" };
    CHECK_CALL(midi_recovered());
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i)
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, bad[i], ZSD_FS_READ));
    ASSERT_EQ(0, opens);
    PASS();
}

TEST create_with_long_name_is_invalid(void)
{
    CHECK_CALL(midi_recovered());
    ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, "Long File Name.ZIR", ZSD_FS_CREATE));
    ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, "Long File Name.ZIR", ZSD_FS_TRUNCATE));
    PASS();
}

SUITE(long_names)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(list_shows_long_names_of_regular_files);
    RUN_TEST(list_filters_suffix_without_case);
    RUN_TEST(list_first_counts_listed_files);
    RUN_TEST(list_rejects_long_suffix);
    RUN_TEST(read_opens_long_name_without_case);
    RUN_TEST(read_opens_read_only_file);
    RUN_TEST(read_of_absent_name_is_not_found);
    RUN_TEST(read_of_directory_is_not_found);
    RUN_TEST(read_of_deleted_slot_is_not_found);
    RUN_TEST(read_of_dotdot_is_invalid);
    RUN_TEST(read_of_63_bytes_reaches_stock);
    RUN_TEST(read_of_64_bytes_is_too_long);
    RUN_TEST(read_rejects_names_outside_the_rule);
    RUN_TEST(create_with_long_name_is_invalid);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(lease);
    RUN_SUITE(recovery);
    RUN_SUITE(file_ops);
    RUN_SUITE(removal);
    RUN_SUITE(long_names);
    GREATEST_MAIN_END();
}
