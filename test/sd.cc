/* Runtime SDFS (boot/fs.cc), for those who change the SD code: the lease,
 * recovery and removal, then long names, create and overwrite in /ZOIB.
 * stock/fs.h models the stock card and FAT layer on an eight-sector card
 * whose volume survives a card swap. */
#include "test.h"
#include "stock/fs.h"

/* The fs.cc host hooks for SSYNC and the cycle counter, and the resident
 * card watch. */
static void barrier(void) {}
static unsigned cycles(void) { return 0; }
zoib_result zsd_watch(void) { return ZOIB_OK; }
#include "../src/firmware/boot/fs.cc"

static int midi, asset;   /* two clients */

/* Stock state at boot; fs.cc state of a fresh boot. */
static void setup(void *udata)
{
    (void)udata;
    fw_free(s.sector);
    stock_fs_reset();
    memset((void *)&s, 0, sizeof s);
    generation = 0;
}

static enum greatest_test_res poll(const void *owner, int want)
{
    int done = -1;
    ASSERT_RC(ZOIB_OK, zsd_fs_poll(owner, nullptr, &done));
    ASSERT_EQ_FMT(want, done, "%d");
    PASS();
}

/* Poll until done or an error; with recover, run the outer poll first. */
static zoib_result settle(const void *owner, unsigned *value, int recover)
{
    for (int i = 0; i < 50; ++i) {
        int done = 0;
        if (recover) zsd_recover();
        zoib_result r = zsd_fs_poll(owner, value, &done);
        if (r != ZOIB_OK || done) return r;
    }
    return ZOIB_ETIMEDOUT;
}

static zoib_result run(const void *owner, unsigned *value) { return settle(owner, value, 0); }

/* asset listed on a present, clean card and holds the lease. */
static enum greatest_test_res leased(void)
{
    insert_card();
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&asset, nullptr, 0, nullptr, 0));
    PASS();
}

/* Recovery started the card for asset; its mount fails. */
static enum greatest_test_res mount_failed(void)
{
    int done = -1;
    CHECK_CALL(leased());
    zsd_recover();
    zsd_recover();
    CHECK_CALL(poll(&asset, 0));
    fail_mount = 1;
    zsd_recover();
    ASSERT_RC(ZOIB_ENOTREADY, zsd_fs_poll(&asset, nullptr, &done));
    ASSERT_EQ_FMT(-1, done, "%d");
    fail_mount = 0;
    PASS();
}

/* midi listed through recovery: a mounted card, no lease. */
static enum greatest_test_res warm(void)
{
    insert_card();
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, nullptr, 0, nullptr, 0));
    ASSERT_RC(ZOIB_OK, settle(&midi, nullptr, 1));
    PASS();
}

/* A warm card; midi created T.TXT and holds the lease. */
static enum greatest_test_res file_open(void)
{
    CHECK_CALL(warm());
    ASSERT_RC(ZOIB_OK, zsd_fs_open(&midi, "T.TXT", ZSD_FS_CREATE));
    ASSERT_RC(ZOIB_OK, run(&midi, nullptr));
    PASS();
}

TEST list_without_card_is_not_ready(void)
{
    ASSERT_RC(ZOIB_ENOTREADY, zsd_fs_list(&midi, nullptr, 0, nullptr, 0));
    PASS();
}

TEST list_on_dirty_fs_is_busy(void)
{
    insert_card();
    fw_fs_dirty = 1;
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_list(&asset, nullptr, 0, nullptr, 0));
    PASS();
}

TEST lease_refuses_other_owner(void)
{
    int done = -1;
    CHECK_CALL(leased());
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_open(&midi, "T.TXT", ZSD_FS_CREATE));
    ASSERT_RC(ZOIB_ESTALE, zsd_fs_poll(&midi, nullptr, &done));
    ASSERT_EQ_FMT(-1, done, "%d");
    PASS();
}

TEST lease_holds_between_operations(void)
{
    CHECK_CALL(file_open());
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_list(&asset, nullptr, 0, nullptr, 0));
    ASSERT_RC(ZOIB_EBUSY, zsd_fs_close(&asset));
    PASS();
}

TEST poll_does_not_init_the_card(void)
{
    CHECK_CALL(leased());
    CHECK_CALL(poll(&asset, 0));
    ASSERT_EQ_FMT(0, init, "%d");
    PASS();
}

TEST recover_unmounts_and_inits_once_per_request(void)
{
    CHECK_CALL(leased());
    zsd_recover();
    zsd_recover();
    ASSERT_EQ_FMT(1, init, "%d");
    ASSERT_EQ_FMT(1, unmounts, "%d");
    ASSERT_EQ_FMT(0, mounts, "%d");
    CHECK_CALL(poll(&asset, 0));
    PASS();
}

TEST failed_mount_is_not_ready(void)
{
    CHECK_CALL(mount_failed());
    PASS();
}

TEST retry_after_failed_mount_inits_and_mounts_without_unmount(void)
{
    CHECK_CALL(mount_failed());
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, nullptr, 0, nullptr, 0));
    ASSERT_RC(ZOIB_OK, settle(&midi, nullptr, 1));
    ASSERT_EQ_FMT(2, init, "%d");
    ASSERT_EQ_FMT(2, mounts, "%d");
    ASSERT_EQ_FMT(1, unmounts, "%d");
    PASS();
}

TEST warm_open_needs_no_recovery(void)
{
    CHECK_CALL(warm());
    unsigned before = init;
    ASSERT_RC(ZOIB_OK, zsd_fs_open(&midi, "T.TXT", ZSD_FS_CREATE));
    ASSERT_RC(ZOIB_OK, run(&midi, nullptr));
    ASSERT_EQ_FMT(before, (unsigned)init, "%u");
    PASS();
}

TEST short_write_stays_in_tail(void)
{
    CHECK_CALL(file_open());
    ASSERT_RC(ZOIB_OK, zsd_fs_write(&midi, "tail", 4));
    ASSERT_RC(ZOIB_OK, run(&midi, nullptr));
    ASSERT_EQ_FMT(4u, s.tail, "%u");
    ASSERT_EQ_FMT(0, writes, "%d");
    PASS();
}

/* After a card swap the volume looks the same: never write or recover. */
TEST removal_quarantines_without_write_or_recovery(void)
{
    int done = -1;
    CHECK_CALL(file_open());
    ASSERT_RC(ZOIB_OK, zsd_fs_write(&midi, "tail", 4));
    ASSERT_RC(ZOIB_OK, run(&midi, nullptr));
    ASSERT_RC(ZOIB_OK, zsd_fs_close(&midi));
    int inits = init;
    zsd_removed(0);
    ASSERT_RC(ZOIB_EQUARANTINED, zsd_fs_poll(&midi, nullptr, &done));
    ASSERT_RC(ZOIB_EQUARANTINED, zsd_fs_list(&asset, nullptr, 0, nullptr, 0));
    zsd_recover();
    ASSERT_EQ_FMT(0, writes, "%d");
    ASSERT_EQ_FMT(inits, init, "%d");
    PASS();
}

SUITE(lease)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(list_without_card_is_not_ready);
    RUN_TEST(list_on_dirty_fs_is_busy);
    RUN_TEST(lease_refuses_other_owner);
    RUN_TEST(lease_holds_between_operations);
}

SUITE(recovery)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(poll_does_not_init_the_card);
    RUN_TEST(recover_unmounts_and_inits_once_per_request);
    RUN_TEST(failed_mount_is_not_ready);
    RUN_TEST(retry_after_failed_mount_inits_and_mounts_without_unmount);
}

SUITE(file_ops)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(warm_open_needs_no_recovery);
    RUN_TEST(short_write_stays_in_tail);
    RUN_TEST(removal_quarantines_without_write_or_recovery);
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

static enum greatest_test_res list_into(const char *suffix, unsigned first, unsigned want,
                                       zsd_fs_entry *out)
{
    unsigned n = 99;
    CHECK_CALL(warm());
    long_dir();
    ASSERT_RC(ZOIB_OK, zsd_fs_list(&midi, suffix, first, out, 4));
    ASSERT_RC(ZOIB_OK, run(&midi, &n));
    ASSERT_EQ_FMT(want, n, "%u");
    PASS();
}

static enum greatest_test_res open_read(const char *name, zoib_result want)
{
    unsigned size = 0;
    CHECK_CALL(warm());
    long_dir();
    ASSERT_RC(ZOIB_OK, zsd_fs_open(&midi, name, ZSD_FS_READ));
    ASSERT_RC(want, run(&midi, &size));
    PASS();
}

TEST list_shows_long_names_of_regular_files(void)
{
    zsd_fs_entry out[4];
    CHECK_CALL(list_into(nullptr, 0, 2, out));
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
    CHECK_CALL(list_into(nullptr, 1, 1, out));
    ASSERT_STR_EQ("A.TXT", out[0].name);
    PASS();
}

TEST list_rejects_long_suffix(void)
{
    char suffix[ZNAME_SIZE + 1];
    zsd_fs_entry out[1];
    memset(suffix, 'Z', ZNAME_SIZE);
    suffix[ZNAME_SIZE] = 0;
    CHECK_CALL(warm());
    ASSERT_RC(ZOIB_EINVAL, zsd_fs_list(&midi, suffix, 0, out, 1));
    PASS();
}

TEST read_opens_long_name_without_case(void)
{
    unsigned char buf[4] = {};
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
    CHECK_CALL(warm());
    ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, "..", ZSD_FS_READ));
    ASSERT_EQ(0, opens);
    PASS();
}

TEST read_name_limit_is_63_bytes(void)
{
    char name[ZNAME_SIZE + 1];
    memset(name, 'N', ZNAME_SIZE);
    name[ZNAME_SIZE] = 0;
    CHECK_CALL(warm());
    long_dir();
    ASSERT_RC(ZOIB_ELIMIT, zsd_fs_open(&midi, name, ZSD_FS_READ));
    name[ZNAME_SIZE - 1] = 0;
    ASSERT_RC(ZOIB_OK, zsd_fs_open(&midi, name, ZSD_FS_READ));
    ASSERT_RC(ZOIB_ENOENT, run(&midi, nullptr));
    ASSERT_EQ(1, opens);
    PASS();
}

TEST read_rejects_names_outside_the_rule(void)
{
    static const char *const bad[] = { "", ".ZIR", "A.ZIR ", "A*.ZIR", "A/B", "A\\B",
        "A:B", "A?B", "A\"B", "A<B", "A>B", "A|B", "caf\xe9", "A\x7f", "A\tB" };
    CHECK_CALL(warm());
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i)
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, bad[i], ZSD_FS_READ));
    ASSERT_EQ(0, opens);
    PASS();
}

TEST create_rejects_names_outside_the_rule(void)
{
    static const char *const bad[] = { "", ".ZIR", "A.ZIR ", "A*.ZIR", "A/B", "caf\xe9" };
    CHECK_CALL(warm());
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, bad[i], ZSD_FS_CREATE));
        ASSERT_RC(ZOIB_EINVAL, zsd_fs_open(&midi, bad[i], ZSD_FS_TRUNCATE));
    }
    PASS();
}

SUITE(long_names)
{
    SET_SETUP(setup, nullptr);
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
    RUN_TEST(read_name_limit_is_63_bytes);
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
        assert(sector < 10 && i < 16);
        snprintf((char *)e, 12, "F%u_%02u     ", sector, i);
        memcpy(e + 8, "TXT", 3);
        e[11] = 0x20;
    }
}

static enum greatest_test_res create(const char *name, zsd_fs_mode mode, zoib_result want)
{
    unsigned size = 99;
    CHECK_CALL(warm());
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

TEST long_truncate_of_absent_name_creates(void)
{
    CHECK_CALL(create(long_name, ZSD_FS_TRUNCATE, ZOIB_OK));
    CHECK_CALL(created_at(long_name, 2, 2));
    PASS();
}

TEST long_create_of_63_bytes_takes_6_slots(void)
{
    char name[ZNAME_SIZE];
    memset(name, 'N', ZNAME_SIZE - 1);
    name[ZNAME_SIZE - 1] = 0;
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
 * sectors per cluster. */
TEST run_in_unaligned_data_region_is_dir_full(void)
{
    volume.cluster_sectors = 4;
    volume.data_lba = 3;
    fill(0, 15);
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    PASS();
}

TEST create_without_end_marker_is_dir_full(void)
{
    fill(0, 16);
    CHECK_CALL(create(long_name, ZSD_FS_CREATE, ZOIB_EDIRFULL));
    ASSERT_EQ_FMT(0u, creates, "%u");
    setup(nullptr);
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
    SET_SETUP(setup, nullptr);
    RUN_TEST(long_create_passes_name_to_stock);
    RUN_TEST(long_truncate_of_absent_name_creates);
    RUN_TEST(long_create_of_63_bytes_takes_6_slots);
    RUN_TEST(run_crossing_a_sector_inside_a_cluster_fits);
    RUN_TEST(run_reaching_the_cluster_end_is_dir_full);
    RUN_TEST(run_leaving_a_one_sector_cluster_is_dir_full);
    RUN_TEST(run_in_unaligned_data_region_is_dir_full);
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

TEST chain_across_a_sector_is_replaced(void)
{
    volume.cluster_sectors = 2;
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
    CHECK_CALL(warm());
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
    setup(nullptr);
    target();
    CHECK_CALL(kept("LONGFI~1.ZIR", ZSD_FS_CREATE));
    PASS();
}

/* Read-only, hidden and system files: stock omits the last two. */
TEST file_with_attributes_keeps_its_name(void)
{
    static const unsigned attr[] = { 0x21, 0x22, 0x24 };
    for (unsigned i = 0; i < sizeof attr / sizeof *attr; ++i) {
        setup(nullptr);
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

/* Remove: the run that TRUNCATE would replace, from its first slot, here
 * across a one-sector cluster. */
TEST run_across_a_cluster_is_removed(void)
{
    fat[2] = 3;
    fill(0, 15);
    at = 15;
    target();
    CHECK_CALL(create(long_name, ZSD_FS_REMOVE, ZOIB_OK));
    ASSERT(!s.file && !s.sector && !s.owner && !fw_fs_dirty);
    ASSERT_EQ_FMT(1u, truncates, "%u");
    ASSERT_EQ_FMT(0xe5, slot_at(15)[0], "%#x");
    ASSERT_EQ_FMT(0xe5, slot_at(16)[0], "%#x");
    ASSERT_EQ_FMT(0xe5, slot_at(17)[0], "%#x");
    ASSERT_EQ_FMT('F', slot_at(14)[0], "%c");
    ASSERT_EQ_FMT(0, slot_at(18)[0], "%d");
    PASS();
}

/* Stock calls A.B.C short; REMOVE matches the display name only. */
TEST remove_of_name_that_stock_calls_short(void)
{
    add_long("A.B.C", "A.B.C", "AB~1    C  ", 0x20, 100, 5);
    CHECK_CALL(create("a.b.c", ZSD_FS_REMOVE, ZOIB_OK));
    ASSERT_EQ_FMT(1u, truncates, "%u");
    ASSERT_EQ_FMT(0xe5, slot_at(0)[0], "%#x");
    ASSERT_EQ_FMT(0xe5, slot_at(1)[0], "%#x");
    PASS();
}

TEST remove_of_absent_name_is_not_found(void)
{
    fill(0, 3);
    CHECK_CALL(create("A.TXT", ZSD_FS_REMOVE, ZOIB_ENOENT));
    ASSERT(!s.file && !s.owner);
    ASSERT_EQ_FMT(0u, opens, "%u");
    PASS();
}

SUITE(overwrite)
{
    SET_SETUP(setup, nullptr);
    RUN_TEST(valid_chain_is_replaced);
    RUN_TEST(chain_across_a_sector_is_replaced);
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
    RUN_TEST(run_across_a_cluster_is_removed);
    RUN_TEST(remove_of_name_that_stock_calls_short);
    RUN_TEST(remove_of_absent_name_is_not_found);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(lease);
    RUN_SUITE(recovery);
    RUN_SUITE(file_ops);
    RUN_SUITE(long_names);
    RUN_SUITE(create_names);
    RUN_SUITE(overwrite);
    GREATEST_MAIN_END();
}
