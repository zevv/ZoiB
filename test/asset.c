/* ZBASE ASSET logic with fake SDFS, SCHED and list binding, and the
 * saveable data of the proxy (proxy.c) with fake jacks and lists. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "test.h"
#include "fake/sdfs.h"
#include "fake/sched.h"
#include "fake/list.h"

static int allocs, frees, fail_alloc;
void *fw_alloc(int kind, unsigned n)
{
    if (kind != ZALLOC_SDRAM || fail_alloc) return 0;
    ++allocs;
    return calloc(1, n);
}
void fw_free(void *p)
{
    ++frees;
    free(p);
}

const struct zoib_SDFS_v2 *zasset_fs = &fake_sdfs_api;
const struct zoib_SCHED_v1 *zasset_sched = &fake_sched_api;
#include "../src/firmware/packages/system/zbase/asset.c"

/* proxy.c creates one jack for an unknown instance. */
const char *const fw_str_option_err = "option err";
static zjack_t fake_jack;
static zlist_t fake_node;
zjack_t *fw_jack_new(zinst_t *inst, int dir, int type, const char *name, zjack_fmt_fn fmt,
                     zjack_level_fn level, int arg6)
{
    (void)inst; (void)dir; (void)type; (void)name; (void)fmt; (void)level; (void)arg6;
    return &fake_jack;
}
zlist_t *fw_list_append(zlist_t **head, void *item)
{
    fake_node.item = item;
    fake_node.next = 0;
    *head = &fake_node;
    return &fake_node;
}
#include "../src/firmware/packages/system/zbase/proxy.c"

static int busy;
static int reader_busy(void) { return busy; }
static const struct zasset_type ir = {
    .title = "IR", .suffix = ".ZIR", .def = "ROOM.ZIR", .plural = "IRs", .busy = reader_busy };
static const struct zasset_type nam = {
    .title = "NAM", .suffix = ".ZNA", .def = "MODEL.ZNA", .plural = "models", .busy = reader_busy };

static zinst_t inst, other;
static int changes, dones;
static zinst_t *changed_inst;
static uint8_t done_opts[ZOIA_NOPTS];
static const uint8_t saved[ZOIA_NOPTS] = { 0, 0, 0, 0, 0, 0, 0, 9 };

static void changed(zinst_t *i) { ++changes; changed_inst = i; }
static void done(const uint8_t *opts) { ++dones; memcpy(done_opts, opts, sizeof done_opts); }

static void setup(void *udata)
{
    (void)udata;
    while (bindings) zasset_release(bindings->inst);
    free(picker.scan);
    memset(&picker, 0, sizeof picker);
    fake_sdfs_reset();
    fake_sched_reset();
    fake_list_reset();
    allocs = frees = fail_alloc = busy = changes = dones = 0;
    changed_inst = 0;
    memset(done_opts, 0xee, sizeof done_opts);
    memcpy(inst.opt, saved, sizeof inst.opt);
    memcpy(other.opt, saved, sizeof other.opt);
}

typedef void codec_fn(zinst_t *, void **, unsigned *, int);

/* A stock load: the record bytes after the parameters, size from word 7. */
static void load_bytes(zinst_t *i, const void *bytes, unsigned size)
{
    void *buf = (void *)bytes;
    zasset_codec(i, &buf, &size, 0);
}

static void load_record(zinst_t *i, unsigned version, const char *name)
{
    struct record r;
    memset(&r, 0, sizeof r);
    r.version = version;
    strcpy(r.name, name);
    load_bytes(i, &r, sizeof r);
}

/* A stock save: the codec allocates, the caller copies and frees. */
static unsigned save_bytes(codec_fn *codec, zinst_t *i, uint8_t *out)
{
    void *buf = 0;
    unsigned size = 12345;
    codec(i, &buf, &size, 1);
    if (buf && size) memcpy(out, buf, size);
    if (buf) fw_free(buf);
    return size;
}

static enum greatest_test_res name_is(zinst_t *i, const char *want)
{
    char name[ZSD_FS_NAME_SIZE];
    ASSERT_RC(ZOIB_OK, zasset_name(i, name, sizeof name));
    ASSERT_STR_EQ(want, name);
    PASS();
}

/* Bind inst, open the picker on it and run the scan to its end. */
static enum greatest_test_res open_list(const struct zasset_type *t)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, t, changed));
    zasset_pick(&inst, 0, done);
    ASSERT_EQ(1, zasset_browsing());
    ASSERT(fake_sched_drain(10) < 10);
    PASS();
}

static void add_files(int n, const char *suffix)
{
    char name[32];
    for (int i = 0; i < n; ++i) {
        snprintf(name, sizeof name, "F%04d%s", i, suffix);
        fake_sdfs_add(name);
    }
}

static enum greatest_test_res notice_returns_unchanged(const char *text)
{
    ASSERT_STR_EQ(text, fake_list.notice);
    ASSERT_EQ(0, dones);
    fake_list_dismiss();
    ASSERT_EQ(1, dones);
    ASSERT_MEM_EQ(inst.opt, done_opts, sizeof done_opts);
    ASSERT_EQ(0, changes);
    ASSERT_EQ(0, zasset_browsing());
    PASS();
}

TEST list_shows_suffix_files_in_stock_order(void)
{
    fake_sdfs_add("ROOM.ZIR");
    fake_sdfs_add("README.TXT");
    fake_sdfs_add("B.ZIR");
    fake_sdfs_add("MODEL.ZNA");
    fake_sdfs_add("A.ZIR");
    fake_sdfs_add("b2.zir");
    CHECK_CALL(open_list(&ir));
    ASSERT_STR_EQ(".ZIR", fake_sdfs.suffix);
    ASSERT_EQ(MAX_LISTED + 1, (int)fake_sdfs.capacity);
    ASSERT_EQ(1, fake_list.opens);
    ASSERT_EQ(1, fake_list.draws);
    ASSERT_STR_EQ("IR", fake_list.title);
    ASSERT_EQ(4, fake_list.rows);
    ASSERT_STR_EQ("ROOM.ZIR", fake_list_row(0));
    ASSERT_STR_EQ("B.ZIR", fake_list_row(1));
    ASSERT_STR_EQ("A.ZIR", fake_list_row(2));
    ASSERT_STR_EQ("b2.zir", fake_list_row(3));
    ASSERT_STR_EQ("", fake_list_row(4));
    PASS();
}

/* Every file that SDFS lists, as SDFS names it. */
TEST list_shows_long_names(void)
{
    fake_sdfs_add("Long File Name.ZIR");
    fake_sdfs_add("A.ZIR");
    fake_sdfs_add("A Name Of Exactly 63 Bytes, Which Is The Limit Of zname.h 1.ZIR");
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(3, fake_list.rows);
    ASSERT_STR_EQ("Long File Name.ZIR", fake_list_row(0));
    ASSERT_STR_EQ("A.ZIR", fake_list_row(1));
    ASSERT_STR_EQ("A Name Of Exactly ..", fake_list_row(2));
    PASS();
}

TEST row_shortens_a_long_name(void)
{
    char out[ROW + 1];
    shorten(out, "ABCDEFGHIJKLMNOPQRSTU");
    ASSERT_STR_EQ("ABCDEFGHIJKLMNOPQR..", out);
    shorten(out, "ABCDEFGHIJKLMNOPQRST");
    ASSERT_STR_EQ("ABCDEFGHIJKLMNOPQRST", out);
    shorten(out, "ABCDEFGHIJKLMNOPQR");
    ASSERT_STR_EQ("ABCDEFGHIJKLMNOPQR", out);
    PASS();
}

TEST list_preselects_current_file(void)
{
    fake_sdfs_add("C.ZIR");
    fake_sdfs_add("B.ZIR");
    fake_sdfs_add("A.ZIR");
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_record(&inst, 1, "b.zir");  /* stock opens without case */
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(1, fake_list.cursor);
    PASS();
}

TEST list_preselects_the_default_file(void)
{
    fake_sdfs_add("A.ZIR");
    fake_sdfs_add("ROOM.ZIR");
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(1, fake_list.cursor);
    PASS();
}

TEST pick_stores_name_and_leaves_options(void)
{
    fake_sdfs_add("HALL.ZIR");
    fake_sdfs_add("A.ZIR");
    CHECK_CALL(open_list(&ir));
    fake_list_pick(0);
    ASSERT_EQ(1, changes);
    ASSERT_EQ(&inst, changed_inst);
    ASSERT_EQ(1, dones);
    ASSERT_MEM_EQ(saved, done_opts, sizeof saved);
    ASSERT_MEM_EQ(saved, inst.opt, sizeof saved);
    CHECK_CALL(name_is(&inst, "HALL.ZIR"));
    ASSERT_EQ(0, zasset_browsing());
    ASSERT_EQ(allocs - 1, frees); /* only the binding remains */
    PASS();
}

TEST pick_a_long_name(void)
{
    fake_sdfs_add("A.ZIR");
    fake_sdfs_add("Long File Name, Longer Than A Row.ZIR");
    CHECK_CALL(open_list(&ir));
    ASSERT_STR_EQ("Long File Name, Lo..", fake_list_row(1));
    fake_list_pick(1);
    CHECK_CALL(name_is(&inst, "Long File Name, Longer Than A Row.ZIR"));
    fake_list.edited = &inst;
    ASSERT_STR_EQ("Long File Name, Lo..", zasset_label(&inst, 0, 0));
    ASSERT_MEM_EQ(saved, done_opts, sizeof saved);
    PASS();
}

TEST pick_repairs_an_invalid_record(void)
{
    uint8_t r[ZASSET_RECORD_SIZE] = { 7 };
    fake_sdfs_add("A.ZIR");
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_bytes(&inst, r, sizeof r);
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(0, fake_list.cursor);
    fake_list_pick(0);
    CHECK_CALL(name_is(&inst, "A.ZIR"));
    PASS();
}

TEST cancel_leaves_options_unchanged(void)
{
    fake_sdfs_add("A.ZIR");
    CHECK_CALL(open_list(&ir));
    fake_list_back();
    ASSERT_EQ(1, dones);
    ASSERT_MEM_EQ(inst.opt, done_opts, sizeof done_opts);
    ASSERT_EQ(0, changes);
    ASSERT_EQ(allocs - 1, frees);
    PASS();
}

TEST cancel_during_scan_waits_for_the_list(void)
{
    fake_sdfs_add("A.ZIR");
    fake_sdfs.pending = 3;
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    zasset_pick(&inst, 0, done);
    ASSERT(fake_sched_run());
    ASSERT(fake_sched_run());
    fake_list_back();
    ASSERT_EQ(0, dones);    /* SDFS still borrows the buffer */
    ASSERT(fake_sched_drain(10) < 10);
    ASSERT_EQ(0, fake_sdfs.pending);
    ASSERT_EQ(0, fake_list.draws);
    ASSERT_EQ(1, dones);
    ASSERT_MEM_EQ(inst.opt, done_opts, sizeof done_opts);
    ASSERT_EQ(allocs - 1, frees);
    PASS();
}

TEST limit_shows_notice(void)
{
    add_files(129, ".ZIR");
    CHECK_CALL(open_list(&ir));
    CHECK_CALL(notice_returns_unchanged("Max 128 IRs.\nBACK: return"));
    PASS();
}

TEST limit_allows_128(void)
{
    add_files(128, ".ZIR");
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(128, fake_list.rows);
    PASS();
}

TEST nam_notices_use_its_type(void)
{
    add_files(129, ".ZNA");
    CHECK_CALL(open_list(&nam));
    CHECK_CALL(notice_returns_unchanged("Max 128 models.\nBACK: return"));
    PASS();
}

TEST no_file_shows_notice(void)
{
    fake_sdfs_add("ROOM.ZIR");
    CHECK_CALL(open_list(&nam));
    CHECK_CALL(notice_returns_unchanged("No .ZNA in /ZOIB.\nBACK: return"));
    PASS();
}

/* Other files do not count against the limit. */
TEST limit_counts_only_the_type(void)
{
    add_files(50, ".TXT");
    add_files(128, ".ZIR");
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(128, fake_list.rows);
    PASS();
}

TEST read_failure_shows_notice(void)
{
    fake_sdfs.poll_rc = ZOIB_EIO;
    CHECK_CALL(open_list(&ir));
    CHECK_CALL(notice_returns_unchanged("SD read failed.\nBACK: return"));
    ASSERT_EQ(allocs - 1, frees);
    PASS();
}

TEST failed_arm_cannot_start(void)
{
    fake_sched.fail_at = 1;
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(0, fake_sdfs.lists);
    ASSERT_EQ(0, fake_list.draws);
    CHECK_CALL(notice_returns_unchanged("Cannot start SD list.\nBACK: return"));
    ASSERT_EQ(allocs - 1, frees);
    PASS();
}

TEST failed_rearm_keeps_the_buffer(void)
{
    fake_sdfs.pending = 1;
    fake_sched.fail_at = 2;
    CHECK_CALL(open_list(&ir));
    CHECK_CALL(notice_returns_unchanged("SD stopped. Reboot."));
    ASSERT_EQ(allocs - 2, frees); /* SDFS still borrows the scan buffer */
    PASS();
}

TEST busy_reader_refuses_scan(void)
{
    busy = 1;
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(0, fake_sdfs.lists);
    ASSERT_EQ(1, allocs);   /* the binding only */
    CHECK_CALL(notice_returns_unchanged("SD busy.\nBACK: return"));
    PASS();
}

TEST second_pick_while_open_is_ignored(void)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    ASSERT_RC(ZOIB_OK, zasset_bind(&other, &ir, changed));
    zasset_pick(&inst, 0, done);
    zasset_pick(&other, 0, done);
    ASSERT_EQ(1, fake_sched.arms);
    ASSERT_EQ(&inst, picker.inst);
    PASS();
}

/* The option bytes no longer matter: a former key is ignored. */
TEST new_binding_is_the_default_file(void)
{
    inst.opt[1] = 0x4a;
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    CHECK_CALL(name_is(&inst, "ROOM.ZIR"));
    PASS();
}

TEST rebind_keeps_the_file(void)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_record(&inst, 1, "HALL.ZIR");
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    CHECK_CALL(name_is(&inst, "HALL.ZIR"));
    PASS();
}

TEST codec_save_produces_the_record(void)
{
    uint8_t out[128], want[ZASSET_RECORD_SIZE] = { 1, 'h', 'a', 'l', 'l', '.', 'Z', 'I', 'R' };
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_record(&inst, 1, "hall.ZIR");
    ASSERT_EQ(ZASSET_RECORD_SIZE, (int)save_bytes(zasset_codec, &inst, out));
    ASSERT_MEM_EQ(want, out, sizeof want);
    memset(want, 0, sizeof want);
    want[0] = 1;
    ASSERT_RC(ZOIB_OK, zasset_bind(&other, &ir, changed));
    ASSERT_EQ(ZASSET_RECORD_SIZE, (int)save_bytes(zasset_codec, &other, out));
    ASSERT_MEM_EQ(want, out, sizeof want);  /* the default file */
    ASSERT_EQ(allocs, frees + 2);           /* the two bindings */
    PASS();
}

/* The size stays fixed for PATCH (struct zmod.private_size). */
TEST codec_save_of_an_unbound_instance_is_the_default(void)
{
    uint8_t out[128], want[ZASSET_RECORD_SIZE] = { 1 };
    ASSERT_EQ(ZASSET_RECORD_SIZE, (int)save_bytes(zasset_codec, &inst, out));
    ASSERT_MEM_EQ(want, out, sizeof want);
    fail_alloc = 1;
    ASSERT_EQ(0, (int)save_bytes(zasset_codec, &inst, out));
    PASS();
}

TEST codec_load_restores_the_name_and_fires_changed(void)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &nam, changed));
    load_record(&inst, 1, "JUMP2.ZNA");
    ASSERT_EQ(1, changes);
    ASSERT_EQ(&inst, changed_inst);
    CHECK_CALL(name_is(&inst, "JUMP2.ZNA"));
    ASSERT_MEM_EQ(saved, inst.opt, sizeof saved);
    PASS();
}

TEST codec_load_of_an_empty_name_is_the_default(void)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_record(&inst, 1, "HALL.ZIR");
    load_record(&inst, 1, "");
    ASSERT_EQ(2, changes);
    CHECK_CALL(name_is(&inst, "ROOM.ZIR"));
    PASS();
}

/* Stock passes the stored size: a short record is padded, a longer one
 * is cut at the record size. */
TEST codec_load_of_another_size(void)
{
    uint8_t bytes[200] = { 1, 'A', '.', 'Z', 'I', 'R' };
    char name[ZSD_FS_NAME_SIZE];
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_bytes(&inst, bytes, 6);
    CHECK_CALL(name_is(&inst, "A.ZIR"));
    load_bytes(&inst, bytes, 1);
    CHECK_CALL(name_is(&inst, "ROOM.ZIR"));
    memset(bytes + 1, 'B', 150);
    load_bytes(&inst, bytes, sizeof bytes);
    ASSERT_RC(ZOIB_EOPTIONS, zasset_name(&inst, name, sizeof name));
    PASS();
}

TEST codec_load_without_a_binding_is_ignored(void)
{
    load_record(&inst, 1, "HALL.ZIR");
    ASSERT_EQ(0, changes);
    ASSERT_EQ(0, allocs);
    PASS();
}

TEST long_name_round_trip(void)
{
    static const char name[] = "A Name Of Exactly 63 Bytes, Which Is The Limit Of zname.h 1.ZIR";
    uint8_t out[128];
    ASSERT_EQ(ZNAME_SIZE - 1, (int)strlen(name));
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_record(&inst, 1, name);
    ASSERT_EQ(ZASSET_RECORD_SIZE, (int)save_bytes(zasset_codec, &inst, out));
    ASSERT_RC(ZOIB_OK, zasset_bind(&other, &ir, changed));
    load_bytes(&other, out, ZASSET_RECORD_SIZE);
    CHECK_CALL(name_is(&other, name));
    fake_list.edited = &other;
    ASSERT_STR_EQ("A Name Of Exactly ..", zasset_label(&other, 0, 0));
    PASS();
}

/* An invalid record is an error state, never the default file, and a
 * save writes it back unchanged. */
static enum greatest_test_res invalid_record(const uint8_t *record)
{
    char name[ZSD_FS_NAME_SIZE] = "x";
    uint8_t out[128];
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_bytes(&inst, record, ZASSET_RECORD_SIZE);
    ASSERT_EQ(1, changes);
    ASSERT_RC(ZOIB_EOPTIONS, zasset_name(&inst, name, sizeof name));
    ASSERT_STR_EQ("x", name);
    fake_list.edited = &inst;
    ASSERT_STR_EQ("invalid", zasset_label(&inst, 0, 0));
    ASSERT_EQ(ZASSET_RECORD_SIZE, (int)save_bytes(zasset_codec, &inst, out));
    ASSERT_MEM_EQ(record, out, ZASSET_RECORD_SIZE);
    PASS();
}

TEST unknown_version_is_invalid(void)
{
    uint8_t r[ZASSET_RECORD_SIZE] = { 2, 'A', '.', 'Z', 'I', 'R' };
    CHECK_CALL(invalid_record(r));
    PASS();
}

TEST name_outside_the_rule_is_invalid(void)
{
    static const char *bad[] = { "A*.ZIR", "A.ZNA", ".ZIR", "A.ZIR ", "\x7f.ZIR" };
    for (unsigned i = 0; i <= sizeof bad / sizeof *bad; ++i) {
        uint8_t r[ZASSET_RECORD_SIZE] = { 1 };
        if (i < sizeof bad / sizeof *bad) memcpy(r + 1, bad[i], strlen(bad[i]));
        else memset(r + 1, 'A', ZNAME_SIZE);   /* no NUL */
        setup(0);
        CHECK_CALL(invalid_record(r));
    }
    PASS();
}

TEST label_shortens_as_the_rows(void)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    fake_list.edited = &inst;
    load_record(&inst, 1, "ABCDEFGHIJKLMNOP.ZIR");
    ASSERT_STR_EQ("ABCDEFGHIJKLMNOP.ZIR", zasset_label(&inst, 0, 0));
    load_record(&inst, 1, "ABCDEFGHIJKLMNOPQ.ZIR");
    ASSERT_STR_EQ("ABCDEFGHIJKLMNOPQ...", zasset_label(&inst, 0, 0));
    PASS();
}

/* DEC-018: a patch loaded while the module is absent keeps its saveable
 * data in the placeholder, and a save writes it back. */
TEST unknown_module_keeps_its_record(void)
{
    uint8_t opts[ZOIA_NOPTS] = { 1, 2, 3, 4, 5, 6, 7, 200 }, bytes[300], out[300];
    zinst_t u;
    for (unsigned i = 0; i < sizeof bytes; ++i) bytes[i] = (uint8_t)(i * 7 + 3);
    memset(&u, 0xa5, sizeof u);
    u.jacks = 0;
    ASSERT_EQ(1, zmod_init(&u, opts));
    ASSERT_EQ(&unknown_desc, u.desc);
    ASSERT_MEM_EQ(opts, u.opt, sizeof opts);
    ASSERT_EQ(0, (int)save_bytes((codec_fn *)unknown_desc.cb[6], &u, out));
    void *buf = bytes;
    unsigned size = sizeof bytes;
    ((codec_fn *)proxy_desc.cb[6])(&u, &buf, &size, 0);   /* stock: the template */
    ASSERT_EQ(sizeof bytes, save_bytes((codec_fn *)u.desc->cb[6], &u, out));
    ASSERT_MEM_EQ(bytes, out, sizeof bytes);
    ASSERT_EQ(0, changes);
    fw_free(u.state);   /* stock fw_inst_free */
    ASSERT_EQ(allocs, frees);
    PASS();
}

TEST name_needs_binding_and_room(void)
{
    char name[ZSD_FS_NAME_SIZE];
    ASSERT_RC(ZOIB_ENOENT, zasset_name(&inst, name, sizeof name));
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    ASSERT_RC(ZOIB_EINVAL, zasset_name(&inst, name, sizeof name - 1));
    PASS();
}

TEST label_names_only_the_edited_instance(void)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    load_record(&inst, 1, "HALL.ZIR");
    ASSERT_STR_EQ("browse", zasset_label(&inst, 0, 0));
    fake_list.edited = &inst;
    ASSERT_STR_EQ("HALL.ZIR", zasset_label(&inst, 0, 0));
    ASSERT_STR_EQ("browse", zasset_label(0, 0, 0));
    PASS();
}

TEST special_is_option_zero_of_a_bound_instance(void)
{
    ASSERT_EQ(0, zasset_special(&inst, 0));
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    ASSERT_EQ(1, zasset_special(&inst, 0));
    ASSERT_EQ(0, zasset_special(&inst, 1));
    ASSERT_EQ(0, zasset_special(0, 0));
    PASS();
}

TEST bind_rejects_bad_type(void)
{
    struct zasset_type t = ir;
    t.suffix = ".ZIRX";
    ASSERT_RC(ZOIB_EINVAL, zasset_bind(&inst, &t, changed));
    t = ir;
    t.busy = 0;
    ASSERT_RC(ZOIB_EINVAL, zasset_bind(&inst, &t, changed));
    ASSERT_RC(ZOIB_EINVAL, zasset_bind(&inst, &ir, 0));
    fail_alloc = 1;
    ASSERT_RC(ZOIB_ENOMEM, zasset_bind(&inst, &ir, changed));
    ASSERT_EQ(0, zasset_special(&inst, 0));
    PASS();
}

TEST rebind_keeps_one_binding(void)
{
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &nam, changed));
    ASSERT_EQ(1, allocs);
    zasset_release(&inst);
    ASSERT_EQ(1, frees);
    ASSERT_EQ(0, zasset_special(&inst, 0));
    PASS();
}

TEST freed_instance_is_not_called(void)
{
    fake_sdfs_add("A.ZIR");
    fake_sdfs.pending = 2;
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    zasset_pick(&inst, 0, done);
    ASSERT(fake_sched_run());
    zasset_release(&inst);
    memset(&inst, 0xa5, sizeof inst);   /* the stock frees it */
    ASSERT(fake_sched_drain(10) < 10);
    ASSERT_EQ(1, fake_list.rows);
    ASSERT_STR_EQ("IR", fake_list.title);
    fake_list_pick(0);
    ASSERT_EQ(0, changes);
    ASSERT_EQ(1, dones);
    ASSERT_MEM_EQ(saved, done_opts, sizeof saved);
    ASSERT_EQ(allocs, frees);
    PASS();
}

/* A patch load replaces the screen: no done (stock only reverts the
 * editor), no changed, the options untouched, the picker free again. */
TEST leave_with_list_shown(void)
{
    fake_sdfs_add("A.ZIR");
    CHECK_CALL(open_list(&ir));
    fake_list_leave();
    ASSERT_EQ(0, dones);
    ASSERT_EQ(0, changes);
    ASSERT_MEM_EQ(saved, inst.opt, sizeof saved);
    ASSERT_EQ(0, zasset_browsing());
    ASSERT_EQ(allocs - 1, frees);
    fake_list_leave();          /* a second leave finds nothing open */
    ASSERT_EQ(0, dones);
    CHECK_CALL(open_list(&ir));
    ASSERT_EQ(2, fake_list.draws);
    PASS();
}

TEST leave_during_scan_waits_for_the_list(void)
{
    fake_sdfs_add("A.ZIR");
    fake_sdfs.pending = 3;
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    zasset_pick(&inst, 0, done);
    ASSERT(fake_sched_run());
    ASSERT(fake_sched_run());
    fake_list_leave();
    ASSERT_EQ(1, zasset_browsing()); /* SDFS still borrows the buffer */
    ASSERT_EQ(allocs - 2, frees);
    ASSERT(fake_sched_drain(10) < 10);
    ASSERT_EQ(0, fake_sdfs.pending);
    ASSERT_EQ(0, fake_list.draws);
    ASSERT_EQ(0, fake_list.notices);
    ASSERT_EQ(0, dones);
    ASSERT_EQ(0, changes);
    ASSERT_EQ(0, zasset_browsing());
    ASSERT_EQ(allocs - 1, frees);
    PASS();
}

TEST leave_before_the_scan_starts(void)
{
    fake_sdfs_add("A.ZIR");
    ASSERT_RC(ZOIB_OK, zasset_bind(&inst, &ir, changed));
    zasset_pick(&inst, 0, done);
    fake_list_leave();
    ASSERT(fake_sched_drain(10) < 10);
    ASSERT_EQ(0, fake_sdfs.lists);
    ASSERT_EQ(0, dones);
    ASSERT_EQ(0, zasset_browsing());
    ASSERT_EQ(allocs - 1, frees);
    PASS();
}

TEST leave_after_the_instance_is_freed(void)
{
    fake_sdfs_add("A.ZIR");
    CHECK_CALL(open_list(&ir));
    zasset_release(&inst);
    memset(&inst, 0xa5, sizeof inst);   /* the stock frees it */
    fake_list_leave();
    ASSERT_EQ(0, changes);
    ASSERT_EQ(0, dones);
    ASSERT_EQ(0, zasset_browsing());
    ASSERT_EQ(allocs, frees);
    PASS();
}

TEST leave_during_notice(void)
{
    fake_sdfs_add("README.TXT");
    CHECK_CALL(open_list(&ir));
    ASSERT_STR_EQ("No .ZIR in /ZOIB.\nBACK: return", fake_list.notice);
    fake_list_leave();
    ASSERT_EQ(0, dones);
    ASSERT_EQ(0, zasset_browsing());
    ASSERT_EQ(allocs - 1, frees);
    PASS();
}

SUITE(listing)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(list_shows_suffix_files_in_stock_order);
    RUN_TEST(list_shows_long_names);
    RUN_TEST(row_shortens_a_long_name);
    RUN_TEST(list_preselects_current_file);
    RUN_TEST(list_preselects_the_default_file);
    RUN_TEST(limit_allows_128);
}

SUITE(picking)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(pick_stores_name_and_leaves_options);
    RUN_TEST(pick_a_long_name);
    RUN_TEST(pick_repairs_an_invalid_record);
    RUN_TEST(cancel_leaves_options_unchanged);
    RUN_TEST(cancel_during_scan_waits_for_the_list);
    RUN_TEST(second_pick_while_open_is_ignored);
    RUN_TEST(freed_instance_is_not_called);
    RUN_TEST(leave_with_list_shown);
    RUN_TEST(leave_during_scan_waits_for_the_list);
    RUN_TEST(leave_before_the_scan_starts);
    RUN_TEST(leave_after_the_instance_is_freed);
    RUN_TEST(leave_during_notice);
}

SUITE(notices)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(limit_shows_notice);
    RUN_TEST(nam_notices_use_its_type);
    RUN_TEST(no_file_shows_notice);
    RUN_TEST(limit_counts_only_the_type);
    RUN_TEST(read_failure_shows_notice);
    RUN_TEST(failed_arm_cannot_start);
    RUN_TEST(failed_rearm_keeps_the_buffer);
    RUN_TEST(busy_reader_refuses_scan);
}

SUITE(record)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(codec_save_produces_the_record);
    RUN_TEST(codec_save_of_an_unbound_instance_is_the_default);
    RUN_TEST(codec_load_restores_the_name_and_fires_changed);
    RUN_TEST(codec_load_of_an_empty_name_is_the_default);
    RUN_TEST(codec_load_of_another_size);
    RUN_TEST(codec_load_without_a_binding_is_ignored);
    RUN_TEST(long_name_round_trip);
    RUN_TEST(unknown_version_is_invalid);
    RUN_TEST(name_outside_the_rule_is_invalid);
    RUN_TEST(unknown_module_keeps_its_record);
}

SUITE(binding)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(new_binding_is_the_default_file);
    RUN_TEST(rebind_keeps_the_file);
    RUN_TEST(name_needs_binding_and_room);
    RUN_TEST(label_names_only_the_edited_instance);
    RUN_TEST(label_shortens_as_the_rows);
    RUN_TEST(special_is_option_zero_of_a_bound_instance);
    RUN_TEST(bind_rejects_bad_type);
    RUN_TEST(rebind_keeps_one_binding);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(listing);
    RUN_SUITE(picking);
    RUN_SUITE(notices);
    RUN_SUITE(binding);
    RUN_SUITE(record);
    GREATEST_MAIN_END();
}
