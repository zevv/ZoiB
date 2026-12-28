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
/* The data region from data_lba: /ZOIB starts at cluster 2. fat[c] is the
 * next cluster of c, 0 for the end of the chain. */
static unsigned char disk[8][512];
static const unsigned char *fw_sd_cache = disk[0];
static const struct fw_volume volume0 = { .sector_bytes = 512, .cluster_sectors = 1,
    .cluster_count = 64, .fat_sectors = 1, .data_lba = 2, .fat = fat };
static struct fw_volume volume;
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
static struct fw_file rfile;  /* stock open */
static void fw_release_file(struct fw_file *p) { assert(p == &file || p == &rfile); }
static int fw_fs_resolve(struct fw_dir *p, const char *name, void (*cb)(struct fw_dir *, unsigned))
{
    assert(!strcmp(name, "ZOIB"));
    cb(p, 0);
    return 0;
}
/* As stock 0x18808: letters of either case, digits, the extra characters and
 * dots; at most 8 bytes before the last dot and 4 after it. */
static int fw_fs_short(const char *name)
{
    size_t n = strlen(name), dot = n;
    for (size_t i = 0; i < n; ++i) {
        char c = zname_upper(name[i]);
        if (c == '.') dot = i;
        else if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') &&
                 !strchr("!#$%&'()-@^_`{}~", c))
            return 0;
    }
    return dot <= 8 && (dot == n || n - dot - 1 <= 4);
}
static unsigned fw_cluster_lba(unsigned c) { return volume.data_lba + (c - 2) * volume.cluster_sectors; }
static unsigned fw_next_cluster(unsigned c) { return fat[c] ? fat[c] : 0x0fffffff; }
static void fw_cache_read(unsigned lba, void (*cb)(void))
{
    assert(lba - volume.data_lba < 8);
    fw_sd_cache = disk[lba - volume.data_lba];
    fw_sd_cache_lba = lba;
    cb();
}
void *fw_alloc(int kind, unsigned n) { assert(kind == 2); return calloc(1, n); }
void fw_free(void *p) { free(p); }
static int same_text(const char *a, const char *b);
static char created[ZSD_FS_NAME_SIZE];
static unsigned creates, skew; /* skew: added to the slot that create returns */
/* What the stock parser lists: the display name and the short slot, as a
 * slot number from the start of /ZOIB. */
static struct dirent { const char *name; unsigned is_dir, at; } dirents[16];
static unsigned ndir, opens, truncates, at; /* at: the next free slot */
static unsigned char *slot_at(unsigned n) { return disk[n / 16] + 32 * (n % 16); }

/* As stock 5.41: status 7 for an existing display name. Else the run of N
 * slots starts at the first end marker of the chain; the file is the last
 * slot, at the LBA of the first plus the sectors that the run crosses. */
static int fw_fs_create(struct fw_dir *p, const char *name, void (*cb)(struct fw_file *, unsigned))
{
    assert(p == &dir);
    ++creates;
    snprintf(created, sizeof created, "%s", name);
    for (unsigned i = 0; i < ndir; ++i) {
        if (same_text(dirents[i].name, name)) {
            cb(0, 7);
            return 0;
        }
    }
    unsigned n = fw_fs_short(name) ? 1 : (unsigned)(strlen(name) + 12) / 13 + 1;
    for (unsigned c = p->cluster; c < 0x0ffffff0u; c = fw_next_cluster(c)) {
        for (unsigned j = 0; j < volume.cluster_sectors; ++j) {
            unsigned lba = fw_cluster_lba(c) + j;
            for (unsigned i = 0; i < 16; ++i) {
                if (!disk[lba - volume.data_lba][32 * i]) {
                    file = (struct fw_file){ .lba = lba + ((i + n - 1) >> 4),
                                             .slot = ((i + n - 1) & 15) + skew };
                    cb(&file, 0);
                    return 0;
                }
            }
        }
    }
    abort(); /* stock would extend the directory */
}
#define fw_fs_write(f, off, len, data, a, b, c, cb) ((void)(cb), ++writes, 1)
/* Stock uses only lba and slot of the file; this fake only frees the chain. */
static int fw_fs_truncate(struct fw_file *f, void (*cb)(unsigned))
{
    assert(f == &rfile);
    ++truncates;
    f->size = f->cluster = 0;
    cb(0);
    return 0;
}

/* /ZOIB from cluster 2. Each entry has its display name for the stock parser
 * and its short slot at the next free slot. */
static unsigned char *add_entry(const char *display, const char *short11, unsigned attr,
                                unsigned size, unsigned cluster)
{
    unsigned char *e = slot_at(at);
    memcpy(e, short11, 11);
    e[11] = attr;
    e[20] = cluster >> 16, e[21] = cluster >> 24;
    e[26] = cluster, e[27] = cluster >> 8;
    for (unsigned i = 0; i < 4; ++i) e[28 + i] = size >> (8 * i);
    dirents[ndir++] = (struct dirent){ display, (attr & 0x10) != 0, at++ };
    return e;
}

/* The VFAT slots of an ASCII long name, last part first, then the short
 * slot. Returns the first slot; the short slot follows the chain. */
static unsigned char *add_long(const char *display, const char *name, const char *short11,
                               unsigned attr, unsigned size, unsigned cluster)
{
    static const unsigned char unit[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    unsigned len = (unsigned)strlen(name), n = (len + 12) / 13, sum = 0;
    unsigned char *first = slot_at(at);
    for (unsigned i = 0; i < 11; ++i)
        sum = (((sum >> 1) | ((sum & 1) << 7)) + (unsigned char)short11[i]) & 0xff;
    for (unsigned k = n; k; --k) {
        unsigned char *e = slot_at(at++);
        e[0] = (unsigned char)(k | (k == n ? 0x40 : 0));
        e[11] = 0x0f;
        e[13] = (unsigned char)sum;
        for (unsigned i = 0; i < 13; ++i) {
            unsigned p = (k - 1) * 13 + i;
            unsigned c = p < len ? (unsigned char)name[p] : p == len ? 0 : 0xffff;
            e[unit[i]] = (unsigned char)c, e[unit[i] + 1] = (unsigned char)(c >> 8);
        }
    }
    add_entry(display, short11, attr, size, cluster);
    return first;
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
        const unsigned char *e = slot_at(dirents[i].at);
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
    unsigned n = dirents[found].at;
    const unsigned char *e = slot_at(n);
    rfile = (struct fw_file){ .lba = volume.data_lba + n / 16, .slot = n % 16,
        .size = slot_value(e, 28, 4), .cluster = slot_value(e, 20, 2) << 16 | slot_value(e, 26, 2) };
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
    memset(disk, 0, sizeof disk);
    memset(fat, 0, sizeof fat);
    volume = volume0;
    fw_sd_cache = disk[0];
    ndir = opens = creates = skew = truncates = at = 0;
    created[0] = 0;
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
    add_long("Long File Name.ZIR", "Long File Name.ZIR", "LONGFI~1ZIR", 0x20, 100, 5);
    add_entry("SUB", "SUB        ", 0x10, 0, 6);
    add_long("Orphan.ZIR", "Orphan.ZIR", "ORPHAN  ZIR", 0x20, 10, 7);
    slot_at(at - 1)[0] = 0xe5; /* deleted short slot under its live chain */
    add_long("caf\xe9.ZIR", "caf\xe9.ZIR", "CAF~1   ZIR", 0x20, 10, 8);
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

TEST create_rejects_names_outside_the_rule(void)
{
    static const char *const bad[] = { "", ".ZIR", "A.ZIR ", "A*.ZIR", "A/B", "caf\xe9" };
    CHECK_CALL(midi_recovered());
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, bad[i], ZSD_FS_CREATE));
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, bad[i], ZSD_FS_TRUNCATE));
    }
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
    RUN_TEST(create_rejects_names_outside_the_rule);
}

/* Create. A warm card, /ZOIB empty unless the test fills it. */

static const char long_name[] = "Long File Name.ZIR"; /* 18 bytes: 3 slots */

/* n live short slots from slot 0 of data sector `sector`. */
static void fill(unsigned sector, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        unsigned char *e = disk[sector] + 32 * i;
        snprintf((char *)e, 12, "F%u_%02u     ", sector, i);
        memcpy(e + 8, "TXT", 3);
        e[11] = 0x20;
    }
}

static enum greatest_test_res create(const char *name, zsd_fs_mode mode, zoib_result want)
{
    unsigned size = 99;
    CHECK_CALL(midi_recovered());
    ASSERT_RC(ZOIB_OK, zsd_fs_open(&midi, name, mode));
    ASSERT_RC(want, run(&midi, &size));
    PASS();
}

/* The file that stock created: name, LBA and slot. */
static enum greatest_test_res created_at(const char *name, unsigned lba, unsigned slot)
{
    ASSERT(s.file == &file);
    ASSERT_STR_EQ(name, created);
    ASSERT_EQ_FMT(lba, s.file->lba, "%u");
    ASSERT_EQ_FMT(slot, s.file->slot, "%u");
    PASS();
}

TEST long_create_passes_name_to_stock(void)
{
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at(long_name, 2, 2));
    PASS();
}

TEST long_create_takes_extensionless_name(void)
{
    CHECK_CALL(create("Readme for the pedal", ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at("Readme for the pedal", 2, 2));
    PASS();
}

TEST long_truncate_of_absent_name_creates(void)
{
    CHECK_CALL(create(long_name, ZSD_FS_TRUNCATE, ZOIB_OK));
    CHECK_CALL(created_at(long_name, 2, 2));
    PASS();
}

TEST long_create_of_63_bytes_takes_6_slots(void)
{
    char name[ZSD_FS_NAME_SIZE];
    memset(name, 'N', ZSD_FS_NAME_SIZE - 1);
    name[ZSD_FS_NAME_SIZE - 1] = 0;
    fill(0, 10);
    CHECK_CALL(create(name, ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at(name, 2, 15));
    PASS();
}

TEST run_crossing_a_sector_inside_a_cluster_fits(void)
{
    volume.cluster_sectors = 2;
    fill(0, 15);
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at(long_name, 3, 1));
    PASS();
}

TEST run_reaching_the_cluster_end_is_dir_full(void)
{
    volume.cluster_sectors = 2;
    fat[2] = 3;
    fill(0, 16);
    fill(1, 15);
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    ASSERT(!s.file && !s.sector);
    PASS();
}

TEST run_leaving_a_one_sector_cluster_is_dir_full(void)
{
    fat[2] = 3;
    fill(0, 15);
    CHECK_CALL(create(long_name, ZSD_FS_TRUNCATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

/* Stock tests the absolute LBA: a cluster start at LBA 3 fails with 4
 * sectors per cluster, the sector after it fits. */
TEST run_in_unaligned_data_region_is_dir_full(void)
{
    volume.cluster_sectors = 4;
    volume.data_lba = 3;
    fill(0, 15);
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

TEST run_in_unaligned_data_region_fits_from_aligned_lba(void)
{
    volume.cluster_sectors = 4;
    volume.data_lba = 3;
    fill(0, 16);
    fill(1, 15);
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at(long_name, 5, 1));
    PASS();
}

TEST create_without_end_marker_is_dir_full(void)
{
    fill(0, 16);
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    setup(NULL);
    volume.cluster_sectors = 2;
    fill(0, 16);
    fill(1, 16);
    CHECK_CALL(create("T.TXT", ZSD_FS_TRUNCATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

TEST short_create_in_last_slot_fits(void)
{
    fill(0, 15);
    CHECK_CALL(create("T.TXT", ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at("T.TXT", 2, 15));
    PASS();
}

TEST short_create_in_second_cluster_fits(void)
{
    fat[2] = 3;
    fill(0, 16);
    CHECK_CALL(create("T.TXT", ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at("T.TXT", 3, 0));
    PASS();
}

/* Stock 0x150c4 puts a short name in upper case itself. */
TEST short_name_goes_to_stock_as_given(void)
{
    CHECK_CALL(create("room.zir", ZSD_FS_CREATE, ZOIB_OK));
    CHECK_CALL(created_at("room.zir", 2, 0));
    PASS();
}

TEST short_create_of_existing_slot_exists(void)
{
    add_entry("ROOM.ZIR", "ROOM    ZIR", 0x20, 0, 0);
    CHECK_CALL(create("room.zir", ZSD_FS_CREATE, ZOIB_EEXIST));
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

/* A wrong file slot from stock means the facts are wrong: stop. */
TEST create_at_unexpected_slot_is_quarantined(void)
{
    skew = 1;
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_EQUARANTINED));
    PASS();
}

SUITE(create_names)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(long_create_passes_name_to_stock);
    RUN_TEST(long_create_takes_extensionless_name);
    RUN_TEST(long_truncate_of_absent_name_creates);
    RUN_TEST(long_create_of_63_bytes_takes_6_slots);
    RUN_TEST(run_crossing_a_sector_inside_a_cluster_fits);
    RUN_TEST(run_reaching_the_cluster_end_is_dir_full);
    RUN_TEST(run_leaving_a_one_sector_cluster_is_dir_full);
    RUN_TEST(run_in_unaligned_data_region_is_dir_full);
    RUN_TEST(run_in_unaligned_data_region_fits_from_aligned_lba);
    RUN_TEST(create_without_end_marker_is_dir_full);
    RUN_TEST(short_create_in_last_slot_fits);
    RUN_TEST(short_create_in_second_cluster_fits);
    RUN_TEST(short_name_goes_to_stock_as_given);
    RUN_TEST(short_create_of_existing_slot_exists);
    RUN_TEST(create_at_unexpected_slot_is_quarantined);
}

/* Overwrite. The chain is assembled as stock reads it; TRUNCATE replaces
 * only a file whose chain passes every VFAT check. */

/* 18 bytes: two slots, then the short slot. */
static unsigned char *target(void)
{
    return add_long(long_name, long_name, "LONGFI~1ZIR", 0x20, 100, 5);
}

/* TRUNCATE replaced the file whose short slot is at lba and slot. */
static enum greatest_test_res replaced(const char *name, unsigned lba, unsigned slot)
{
    CHECK_CALL(create(name, ZSD_FS_TRUNCATE, ZOIB_OK));
    ASSERT(s.file == &rfile);
    ASSERT_EQ_FMT(lba, s.file->lba, "%u");
    ASSERT_EQ_FMT(slot, s.file->slot, "%u");
    ASSERT_EQ_FMT(1u, truncates, "%u");
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

/* The name exists and stays as it is. */
static enum greatest_test_res kept(const char *name, zsd_fs_mode mode)
{
    CHECK_CALL(create(name, mode, ZOIB_EEXIST));
    ASSERT(!s.file && !s.sector);
    ASSERT_EQ_FMT(0u, truncates, "%u");
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

TEST valid_chain_is_replaced(void)
{
    target();
    CHECK_CALL(replaced(long_name, 2, 2));
    PASS();
}

TEST replace_matches_without_case(void)
{
    target();
    CHECK_CALL(replaced("LONG FILE NAME.zir", 2, 2));
    PASS();
}

TEST chain_across_a_sector_is_replaced(void)
{
    volume.cluster_sectors = 2;
    fill(0, 15);
    at = 15;
    target();
    CHECK_CALL(replaced(long_name, 3, 1));
    PASS();
}

TEST chain_across_a_cluster_is_replaced(void)
{
    fat[2] = 3;
    fill(0, 15);
    at = 15;
    target();
    CHECK_CALL(replaced(long_name, 3, 1));
    PASS();
}

/* Stock does not test the checksum: it still shows the long name. */
TEST wrong_checksum_keeps_the_file(void)
{
    target();
    slot_at(2)[7] = '2';
    CHECK_CALL(kept(long_name, ZSD_FS_TRUNCATE));
    PASS();
}

/* Stock places the parts by its own count: the name is unchanged. */
TEST wrong_order_keeps_the_file(void)
{
    static const char name[] = "Twenty Seven Characters.ZIR";
    add_long(name, name, "TWENTY~1ZIR", 0x20, 100, 5);
    slot_at(1)[0] = 1, slot_at(2)[0] = 2;
    CHECK_CALL(kept(name, ZSD_FS_TRUNCATE));
    PASS();
}

/* Without 0x40, stock counts 0x02 - 0x40 = 194 entries: the chain takes the
 * rest of /ZOIB and stock lists nothing. The name is absent. */
TEST missing_last_flag_is_absent(void)
{
    target();
    slot_at(0)[0] = 2;
    ndir = 0;
    CHECK_CALL(create(long_name, ZSD_FS_TRUNCATE, ZOIB_OK));
    ASSERT_EQ_FMT(0u, truncates, "%u");
    CHECK_CALL(created_at(long_name, 2, 5));
    PASS();
}

/* An orphan slot takes the next entry as its short slot: the deleted one is
 * listed under the orphan name, the chain after it is intact. */
TEST orphan_slot_before_a_deleted_slot(void)
{
    add_long("Orphan.ZIR", "Orphan.ZIR", "ORPHAN  ZIR", 0x20, 10, 7);
    slot_at(1)[0] = 0xe5;
    slot_at(0)[13] ^= 1;
    target();
    CHECK_CALL(replaced(long_name, 2, 4));
    PASS();
}

TEST orphan_slots_name_the_next_short_slot(void)
{
    add_long("Orphan File.TXT", "Orphan File.TXT", "ORPHAN~1TXT", 0x20, 10, 7);
    memcpy(slot_at(2), "PLAIN   TXT", 11);
    CHECK_CALL(kept("orphan file.txt", ZSD_FS_TRUNCATE));
    PASS();
}

TEST short_slot_alone_matches_its_display_name(void)
{
    add_entry("A+B.TXT", "A+B     TXT", 0x20, 100, 5);
    CHECK_CALL(replaced("a+b.txt", 2, 0));
    PASS();
}

TEST two_matches_keep_the_file(void)
{
    target();
    add_long("LONG FILE NAME.ZIR", "LONG FILE NAME.ZIR", "LONGFI~1ZIR", 0x20, 10, 7);
    CHECK_CALL(kept(long_name, ZSD_FS_TRUNCATE));
    PASS();
}

TEST directory_keeps_its_name(void)
{
    add_long("Long Directory", "Long Directory", "LONGDI~1   ", 0x10, 0, 6);
    CHECK_CALL(kept("long directory", ZSD_FS_TRUNCATE));
    PASS();
}

TEST create_of_existing_long_name_does_not_reach_stock(void)
{
    target();
    CHECK_CALL(kept("long file name.ZIR", ZSD_FS_CREATE));
    PASS();
}

/* The run of a new name would reach the cluster end; the name exists. */
TEST exists_before_dir_full(void)
{
    fat[2] = 3;
    fill(0, 13);
    at = 13;
    target();
    fill(1, 15);
    CHECK_CALL(kept(long_name, ZSD_FS_CREATE));
    PASS();
}

TEST full_directory_replaces_existing_name(void)
{
    fill(0, 13);
    at = 13;
    target();
    CHECK_CALL(replaced(long_name, 2, 15));
    PASS();
}

TEST full_directory_creates_nothing(void)
{
    fill(0, 13);
    at = 13;
    target();
    CHECK_CALL(create("Another Long Name.ZIR", ZSD_FS_TRUNCATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

/* Stock 0x18808 calls these short; they are not 8.3 with an extension. */
TEST name_that_stock_calls_short_is_invalid(void)
{
    static const char *const names[] = { "A.ABCD", "A.B.C", "A.", "README" };
    CHECK_CALL(midi_recovered());
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) {
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, names[i], ZSD_FS_CREATE));
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, names[i], ZSD_FS_TRUNCATE));
    }
    PASS();
}

/* Stock returns the last match of its display name: here another slot. */
TEST replace_at_unexpected_slot_is_quarantined(void)
{
    target();
    add_entry(long_name, "OTHER   TXT", 0x20, 100, 5);
    CHECK_CALL(create(long_name, ZSD_FS_TRUNCATE, ZOIB_EQUARANTINED));
    ASSERT_EQ_FMT(0u, truncates, "%u");
    PASS();
}

TEST short_truncate_replaces_short_slot(void)
{
    add_entry("ROOM.ZIR", "ROOM    ZIR", 0x20, 100, 5);
    CHECK_CALL(replaced("room.zir", 2, 0));
    PASS();
}

TEST short_truncate_replaces_case_only_long_name(void)
{
    add_long("Room.zir", "Room.zir", "ROOM    ZIR", 0x20, 100, 5);
    CHECK_CALL(replaced("ROOM.ZIR", 2, 1));
    PASS();
}

/* Stock create would add a second short slot LONGFI~1.ZIR. */
TEST short_name_of_an_alias_is_taken(void)
{
    target();
    CHECK_CALL(kept("longfi~1.zir", ZSD_FS_TRUNCATE));
    setup(NULL);
    target();
    CHECK_CALL(kept("LONGFI~1.ZIR", ZSD_FS_CREATE));
    PASS();
}

/* Read-only, hidden and system files: stock omits the last two. */
TEST file_with_attributes_keeps_its_name(void)
{
    static const unsigned attr[] = { 0x21, 0x22, 0x24 };
    for (unsigned i = 0; i < sizeof attr / sizeof *attr; ++i) {
        setup(NULL);
        add_entry("A.TXT", "A       TXT", attr[i], 100, 5);
        CHECK_CALL(kept("a.txt", ZSD_FS_TRUNCATE));
    }
    PASS();
}

/* Stock shows the low byte of a unit: U+044C shows as 'L'. */
TEST unit_outside_ascii_keeps_the_file(void)
{
    target();
    slot_at(1)[2] = 0x04;
    CHECK_CALL(kept(long_name, ZSD_FS_TRUNCATE));
    PASS();
}

SUITE(overwrite)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(valid_chain_is_replaced);
    RUN_TEST(replace_matches_without_case);
    RUN_TEST(chain_across_a_sector_is_replaced);
    RUN_TEST(chain_across_a_cluster_is_replaced);
    RUN_TEST(wrong_checksum_keeps_the_file);
    RUN_TEST(wrong_order_keeps_the_file);
    RUN_TEST(missing_last_flag_is_absent);
    RUN_TEST(orphan_slot_before_a_deleted_slot);
    RUN_TEST(orphan_slots_name_the_next_short_slot);
    RUN_TEST(short_slot_alone_matches_its_display_name);
    RUN_TEST(two_matches_keep_the_file);
    RUN_TEST(directory_keeps_its_name);
    RUN_TEST(create_of_existing_long_name_does_not_reach_stock);
    RUN_TEST(exists_before_dir_full);
    RUN_TEST(full_directory_replaces_existing_name);
    RUN_TEST(full_directory_creates_nothing);
    RUN_TEST(name_that_stock_calls_short_is_invalid);
    RUN_TEST(replace_at_unexpected_slot_is_quarantined);
    RUN_TEST(short_truncate_replaces_short_slot);
    RUN_TEST(short_truncate_replaces_case_only_long_name);
    RUN_TEST(short_name_of_an_alias_is_taken);
    RUN_TEST(file_with_attributes_keeps_its_name);
    RUN_TEST(unit_outside_ascii_keeps_the_file);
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
    RUN_SUITE(create_names);
    RUN_SUITE(overwrite);
    GREATEST_MAIN_END();
}
