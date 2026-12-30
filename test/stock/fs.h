/* Stock 5.41 card and FAT layer that boot/fs.cc calls, on an eight-sector
 * fake card. Include before the firmware source. Callbacks run inline: a
 * stock call completes before it returns. */
#ifndef TEST_STOCK_FS_H
#define TEST_STOCK_FS_H
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zoia.h"
#include "zoia_sd.h"
#include "zfs.h"
#include "alloc.h"
#include "sd_busy.h"

/* fw_ipend 0xffe02108, fw_portf 0xffc00700 (card detect, active low),
 * fw_sd_present 0x01030e68, fw_sd_state 0x01030e24, fw_fs_ready 0x01002eec,
 * fw_sd_cache_lba 0x01002ef8. */
static unsigned fw_ipend, fw_portf, fw_sd_present, fw_sd_state;
static unsigned fat[128], fw_fs_ready, fw_sd_cache_lba;
/* The data region from data_lba: /ZOIB starts at cluster 2. fat[c] is the
 * next cluster of c, 0 for the end of the chain. */
static unsigned char disk[8][512];
static const unsigned char *fw_sd_cache = disk[0];   /* 0x01002eb4 */
static const struct fw_volume volume0 = { .sector_bytes = 512, .cluster_sectors = 1,
    .cluster_count = 64, .fat_sectors = 1, .data_lba = 2, .fat = fat };
static struct fw_volume volume;
static struct fw_volume *fw_sd_volume = &volume;    /* 0x01002eb0 */
static struct fw_dir dir = { .cluster = 2 };
static struct fw_file file;   /* stock create */
static struct fw_file rfile;  /* stock open */
static int init, mounts, unmounts, writes, fail_mount;
static char created[ZNAME_SIZE];
static unsigned creates, skew; /* skew: added to the slot that create returns */
/* What the stock parser lists: the display name and the short slot, as a
 * slot number from the start of /ZOIB. */
static struct dirent { const char *name; unsigned is_dir, at; } dirents[16];
static unsigned ndir, opens, truncates, at; /* at: the next free slot */

static unsigned char *slot_at(unsigned n) { return disk[n / 16] + 32 * (n % 16); }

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

/* 0x0001ee20 */
static void fw_sd_abort(unsigned arg) { assert(!arg); }

/* 0x00012968 */
static void fw_fs_unmount(void)
{
    assert(!fw_fs_dirty && fw_fs_ready);
    fw_fs_ready = 0;
    ++unmounts;
}

/* 0x00020300 */
static void fw_sd_init(unsigned a, unsigned b)
{
    assert(a == 1 && b == 3 && !fw_fs_ready && fw_sd_present);
    fw_sd_state = 4;
    ++init;
}

/* 0x000123e8 */
static void fw_fs_mount(void)
{
    assert(fw_sd_state == 4 && !fw_fs_ready);
    fw_fs_ready = !fail_mount;
    ++mounts;
}

/* 0x00011eec, 0x00011fc0, 0x000120b8 */
static struct fw_dir *fw_root_dir(void) { assert(fw_fs_ready); return &dir; }
static void fw_release_dir(struct fw_dir *p) { assert(p == &dir); }
static void fw_release_file(struct fw_file *p) { assert(p == &file || p == &rfile); }

/* 0x00016330: only /ZOIB, which always resolves. */
static int fw_fs_resolve(struct fw_dir *p, const char *name, void (*cb)(struct fw_dir *, unsigned))
{
    assert(!strcmp(name, "ZOIB"));
    cb(p, 0);
    return 0;
}

/* 0x00018808: letters of either case, digits, the extra characters and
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

/* 0x00011814, 0x0001185c */
static unsigned fw_cluster_lba(unsigned c) { return volume.data_lba + (c - 2) * volume.cluster_sectors; }
static unsigned fw_next_cluster(unsigned c) { return fat[c] ? fat[c] : 0x0fffffff; }

/* 0x0001195c: the card answers. */
static int fw_sd_ready(void) { return 1; }

/* 0x00011a1c: the cache is the disk, so a dirty sector is already written. */
static void fw_cache_read(unsigned lba, void (*cb)(void))
{
    assert(lba - volume.data_lba < 8);
    fw_sd_cache = disk[lba - volume.data_lba];
    fw_sd_cache_lba = lba;
    fw_fs_dirty = 0;
    cb();
}

/* 0x00011aa4 */
static void fw_cache_flush(void (*cb)(void))
{
    fw_fs_dirty = 0;
    cb();
}

/* 0x00015000: status 7 for an existing display name. Else the run of N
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

/* 0x00018100: counts the call, never completes. */
#define fw_fs_write(f, off, len, data, a, b, c, cb) ((void)(cb), ++writes, 1)

/* 0x000137c0: stock uses only lba and slot of the file; this fake leaves
 * the FAT and zeroes cluster and size in the short slot. */
static int fw_fs_truncate(struct fw_file *f, void (*cb)(unsigned))
{
    assert(f == &rfile);
    ++truncates;
    f->size = f->cluster = 0;
    unsigned char *e = disk[f->lba - volume.data_lba] + 32 * f->slot;
    memset(e + 20, 0, 2), memset(e + 26, 0, 6);
    cb(0);
    return 0;
}

/* 0x00015e30: every entry of dirents, as the stock parser names it. */
static int fw_fs_list(struct fw_dir *p, fw_list_cb cb)
{
    assert(p == &dir);
    struct fw_entry **list = (struct fw_entry **)calloc(ndir ? ndir : 1, sizeof *list);
    for (unsigned i = 0; i < ndir; ++i) {
        const unsigned char *e = slot_at(dirents[i].at);
        struct fw_entry *f = list[i] = (struct fw_entry *)calloc(1, sizeof *f);
        f->name = (char *)malloc(strlen(dirents[i].name) + 1);
        strcpy(f->name, dirents[i].name);
        memcpy(f->short_name, e, 11);
        f->is_dir = dirents[i].is_dir;
        f->size = slot_value(e, 28, 4);
    }
    cb(list, ndir, 0);
    return 0;
}

/* 0x0001673c: the display name without ASCII case, directories included,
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
        .cluster = slot_value(e, 20, 2) << 16 | slot_value(e, 26, 2), .size = slot_value(e, 28, 4) };
    cb(&rfile, 0);
    return 0;
}

/* 0x00016ab4: each sector of a file holds its cluster number in every byte. */
static int fw_fs_read(struct fw_file *f, unsigned off, unsigned len, unsigned char *buf,
                      int a, int b, int c, void (*cb)(unsigned))
{
    (void)off; (void)a; (void)b; (void)c;
    assert(f == &rfile && len == 512);
    memset(buf, (int)f->cluster, len);
    cb(0);
    return 0;
}

/* Card content. An entry of /ZOIB from cluster 2: its display name for the
 * stock parser and its short slot at the next free slot. */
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

/* At boot: no card, FS ready, an empty /ZOIB in one-sector clusters. */
static void stock_fs_reset(void)
{
    fw_ipend = 0x8000, fw_portf = 0x100, fw_sd_present = 0, fw_sd_state = 0;
    stock_sd_busy_reset();
    stock_alloc_reset();
    fw_fs_ready = 1, fw_sd_cache_lba = 0;
    file = rfile = (struct fw_file){0};
    memset(disk, 0, sizeof disk);
    memset(fat, 0, sizeof fat);
    volume = volume0;
    fw_sd_cache = disk[0];
    ndir = opens = creates = skew = truncates = at = 0;
    created[0] = 0;
    init = mounts = unmounts = writes = fail_mount = 0;
}

static void insert_card(void) { fw_portf = 0, fw_sd_present = 1; }

#endif
