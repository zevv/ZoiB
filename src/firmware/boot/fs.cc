/*
 * SD file access through the stock 5.41 callbacks.
 *
 * A cache hit can complete inline. Even on a miss the callback runs before
 * the queue's busy depth drops. Wait for both the
 * callback and an idle controller before reusing a request's buffers.
 * Only a new list/open may request recovery. Stock init and mount run
 * separately at the outer poll boundary, never in the request handler.
 */

#include "fs.h"
#include "zoia.h"
#include "zsd_busy.h"
#ifndef ZOIB_HOST
#include "bfin.hh"
using bfin::barrier;
using bfin::cycles;
#endif

#define SECTOR          512u
#define FAT_EOC         0x0ffffff8u
#define CALLBACK_CYCLES 800000000u
#define SCAN_SECTORS    128u

enum class FsOperation { Enumerate, OpenFile };

enum class FsPhase {
    Idle,
    InitCard,
    Initialized,
    MountCard,
    Recovered,
    WaitDir,
    WaitList,
    ListEntry,
    WaitScan,
    WaitOpen,
    WaitOpenRead,
    WaitVerify,
    WaitCreate,
    WaitTruncate,
    WaitMark,
    WaitFlush,
    ReadNext,
    WaitRead,
    WriteNext,
    WaitWrite,
    WaitTail,
    Release,
    Dead
};

/* A run of directory slots: the long-name slots, then the short slot. */
struct slot_run {
    unsigned lba;
    unsigned slot;
    unsigned cluster;
    unsigned in_cluster;
    unsigned slots;
};

/* One lease across all packages, including the idle gaps between file ops. */
static struct {
    const void *owner;
    unsigned generation;
    const unsigned *fat;
    zoib_result recovery;
    FsOperation op;
    FsPhase phase;
    const struct fw_volume *volume;
    struct fw_dir *root;
    struct fw_dir *dir;
    struct fw_file *file;
    zsd_fs_mode mode;

    unsigned char *sector;    /* aligned stock SDRAM, never caller memory */
    unsigned started;
    unsigned tail;
    unsigned queued;
    unsigned offset;
    unsigned remain;
    unsigned transferred;
    const unsigned char *src;
    unsigned char *dst;

    char name[ZNAME_SIZE]; /* stock keeps the pointer until its callback */
    char key[11];             /* the short slot that stock makes, when slots is 1 */
    unsigned slots;           /* directory slots that stock create takes */
    char suffix[ZNAME_SIZE];
    struct fw_entry **entries;
    zsd_fs_entry *out;
    unsigned count;
    unsigned index;
    unsigned first;
    unsigned capacity;

    /* Directory scan: the chain counter of stock, the display name of the
     * entry that ends the chain compared with s.name, and the match. */
    unsigned cluster;
    unsigned lba;
    unsigned slot;
    unsigned scans;
    unsigned in_cluster;
    unsigned length;          /* bytes in s.name */
    unsigned left;            /* entries that stock still takes for the chain */
    unsigned end;             /* position of the first NUL of the display name */
    unsigned bad;             /* first position that differs from s.name */
    unsigned char sum;        /* checksum in the first slot of the chain */
    unsigned char keep;       /* TRUNCATE must not replace this entry */
    unsigned char taken;      /* the name is taken by an entry that must stay */
    unsigned char unknown;    /* stock lists an entry whose name we cannot know */
    unsigned matches;
    unsigned match_lba;
    unsigned match_slot;
    unsigned file_size;
    unsigned file_cluster;
    struct slot_run run;      /* the run of the entry that the scan reads */
    struct slot_run head;     /* the run of the match; REMOVE marks it from the first slot */

    /* The callback writes done last. */
    void *result;
    unsigned status;
    unsigned result_count;
    volatile unsigned done;
} s = { 0 };


/* The stock removal path clears controller state but not FS readiness. Its
 * volume address can survive a swap, and allocators can reuse FAT addresses.
 * Remember the edge even if stock remounts before the next client call. */
static volatile unsigned generation = 0;

void zsd_removed(unsigned arg)
{
    generation = generation + 1;
    fw_sd_abort(arg);
}

static int present(void)
{
    return !(fw_portf & 0x100u) && fw_sd_present;
}

static int mounted(void)
{
    const struct fw_volume *v = fw_sd_volume;

    if (!fw_fs_ready || !fw_sd_queue || !fw_sd_cache || !v || !v->fat ||
        v->sector_bytes != SECTOR || fw_sd_state != 4) {
        return 0;
    }

    unsigned n = v->cluster_sectors;
    return n && !(n & (n - 1));
}

static zoib_result quarantine(void)
{
    s.phase = FsPhase::Dead;
    return ZOIB_EQUARANTINED;
}

static int same_card(void)
{
    return s.generation == generation && present() && fw_fs_ready &&
           fw_sd_volume == s.volume && s.volume->fat == s.fat;
}

static zoib_result available(const void *owner, int needs_file)
{
    if (!owner || fw_ipend != 0x8000u) return ZOIB_ESTALE;
    if (s.phase == FsPhase::Dead) return ZOIB_EQUARANTINED;
    if (s.phase != FsPhase::Idle || (s.owner && owner != s.owner)) return ZOIB_EBUSY;
    if (needs_file != (s.file != 0)) return ZOIB_ESTALE;
    if (needs_file && !same_card()) return quarantine();
    if (zsd_busy() || fw_fs_dirty) return ZOIB_EBUSY;
    if (needs_file && !mounted()) return quarantine();
    s.transferred = 0;
    return ZOIB_OK;
}

/* Stock 5.41 0x3af34. These are blocking foreground calls. Let the client
 * collect a pending reply between them; do not run both on one MIDI timeout.
 * Unmount clean stale metadata first: mount replaces its FAT and bitmap. */
void zsd_recover(void)
{
    if (s.phase != FsPhase::InitCard && s.phase != FsPhase::MountCard) return;
    s.recovery = ZOIB_ENOTREADY;
    if (s.generation == generation && present()) {
        if (zsd_busy() || fw_fs_dirty) {
            s.recovery = ZOIB_EBUSY;
        } else if (mounted()) {
            s.recovery = ZOIB_OK; /* stock browser got there first */
        } else if (s.phase == FsPhase::InitCard) {
            if (fw_fs_ready) fw_fs_unmount();
            fw_sd_init(1, 3);
            if (s.generation == generation && present() && fw_sd_state == 4) {
                s.phase = FsPhase::Initialized;
                return;
            }
        } else if (fw_sd_state == 4) {
            fw_fs_mount();
            if (mounted()) s.recovery = ZOIB_OK;
        }
    }
    s.phase = FsPhase::Recovered;
}

static void copy(void *dst, const void *src, unsigned len)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *p = (const unsigned char *)src;

    while (len--) {
        *d++ = *p++;
    }
}


/* Name matching */

static unsigned min(unsigned a, unsigned b)
{
    return a < b ? a : b;
}

static int same(const char *a, const char *b, unsigned len)
{
    while (len--) {
        if (*a++ != *b++) {
            return 0;
        }
    }

    return 1;
}

/* A strict 8.3 name: 1 to 8 bytes, a dot, 1 to 3 bytes, each a letter, a
 * digit or one of !#$%&'()-@^_`{}~. key receives the short slot form: upper
 * case, padded with spaces. A short slot without an extension shows as
 * "NAME." in stock, so the name would not be the one that stock lists. */
static int short_key(const char *name, unsigned n, char key[11])
{
    static const char extra[] = "!#$%&'()-@^_`{}~";
    unsigned pos = 0;
    unsigned end = 8;

    for (unsigned i = 0; i < 11; ++i) {
        key[i] = ' ';
    }

    for (unsigned i = 0; i < n; ++i) {
        char c = zname_upper(name[i]);
        int ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');

        if (c == '.' && pos && end == 8) {
            pos = 8;
            end = 11;
            continue;
        }
        for (const char *p = extra; !ok && *p; ++p) {
            ok = c == *p;
        }
        if (!ok || pos == end) {
            return 0;
        }
        key[pos++] = c;
    }

    return pos > 8;
}


/* Stock callbacks */

static void arm(FsPhase phase)
{
    s.phase = phase;
    s.done = 0;
    s.started = cycles();
    barrier();
}

static void publish(void *result, unsigned count, unsigned status)
{
    s.result = result;
    s.result_count = count;
    s.status = status;
    barrier();
    s.done = 1;
}

static void dir_done(struct fw_dir *dir, unsigned status)
{
    publish(dir, 0, status);
}

static void file_done(struct fw_file *file, unsigned status)
{
    publish(file, 0, status);
}

static void list_done(struct fw_entry **entries, unsigned count, unsigned status)
{
    publish(entries, count, status);
}

static void io_done(unsigned status)
{
    publish(0, 0, status);
}

static void cache_done(void)
{
    publish(0, 0, 0);
}

/* As the stock callbacks of a cache write: status 1 if the card is not ready. */
static void cache_written(void)
{
    publish(0, 0, !fw_sd_ready());
}

static zoib_result submit(int err)
{
    /* A vendor wrapper refusal is not generally a documented cancellation.
     * In particular, enqueue itself can fail without reporting that via err. */
    return err ? quarantine() : ZOIB_OK;
}


/* Start a request */

static zoib_result start_dir(const void *owner)
{
    if (s.generation != generation || !present() || !mounted()) return ZOIB_ENOTREADY;
    if (zsd_busy() || fw_fs_dirty) return ZOIB_EBUSY;
    s.volume = fw_sd_volume;
    s.fat = s.volume->fat;
    s.root = fw_root_dir();
    if (!s.root) return ZOIB_EIO;
    s.owner = owner;
    arm(FsPhase::WaitDir);
    return submit(fw_fs_resolve(s.root, "ZOIB", dir_done));
}

static zoib_result begin(const void *owner, FsOperation op)
{
    zoib_result r = zsd_watch();
    if (r != ZOIB_OK) return r;
    s.generation = generation;
    if (!present()) return ZOIB_ENOTREADY;
    s.op = op;
    if (mounted()) return start_dir(owner);
    s.owner = owner;
    s.phase = FsPhase::InitCard;
    return ZOIB_OK;
}

zoib_result zsd_fs_list(const void *owner, const char *suffix, unsigned first,
                        zsd_fs_entry *entries, unsigned capacity)
{
    zoib_result r = available(owner, 0);
    unsigned n = suffix ? zname_length(suffix) : 0;

    if (r != ZOIB_OK) {
        return r;
    }
    if ((capacity && !entries) || n == ZNAME_SIZE) {
        return ZOIB_EINVAL;
    }

    copy(s.suffix, suffix ? suffix : "", n + 1);

    s.out = entries;
    s.capacity = capacity;
    s.first = first;
    return begin(owner, FsOperation::Enumerate);
}

/* Stock create puts its run of s.slots slots at the first end marker, from
 * the sector it has in the cache, and finds the later sector by adding to that
 * LBA. That is right only inside one cluster, as stock also tests the LBA
 * itself against the cluster size (DEC-039). */
static int run_fits(void)
{
    unsigned k = (s.slot + s.slots - 1) >> 4;
    unsigned spc = s.volume->cluster_sectors; /* a power of two: mounted() */

    return !k || ((s.lba & (spc - 1)) + k < spc &&
                  ((s.lba - s.volume->data_lba) & (spc - 1)) + k < spc);
}

zoib_result zsd_fs_open(const void *owner, const char *name, zsd_fs_mode mode)
{
    if (mode != ZSD_FS_READ && mode != ZSD_FS_CREATE && mode != ZSD_FS_TRUNCATE &&
        mode != ZSD_FS_REMOVE) {
        return ZOIB_EINVAL;
    }

    zoib_result r = available(owner, 0);

    if (r != ZOIB_OK) {
        return r;
    }
    if (!name) {
        return ZOIB_EINVAL;
    }

    unsigned n = zname_length(name);

    if (n == ZNAME_SIZE) {
        return ZOIB_ELIMIT;
    }
    if (!zname_ok(name, n)) {
        return ZOIB_EINVAL;
    }
    copy(s.name, name, n + 1);
    s.length = n;

    /* Stock create 0x150a8 makes one short slot, in upper case, for a name
     * that 0x18808 accepts, else one slot per 13 bytes and the short slot.
     * 0x18808 also accepts names such as "A.ABCD" and "A.B.C"; for those we
     * cannot predict the short slot. */
    s.slots = 1;
    for (unsigned i = 0; i < n; i += 13) { /* stage 1 has no division */
        ++s.slots;
    }
    if ((mode == ZSD_FS_CREATE || mode == ZSD_FS_TRUNCATE) && fw_fs_short(s.name)) {
        if (!short_key(s.name, n, s.key)) {
            return ZOIB_EINVAL;
        }
        s.slots = 1;
    }

    s.mode = mode;
    return begin(owner, FsOperation::OpenFile);
}

zoib_result zsd_fs_read(const void *owner, unsigned offset, void *dst, unsigned length)
{
    zoib_result r = available(owner, 1);

    if (r != ZOIB_OK) {
        return r;
    }
    if (s.mode != ZSD_FS_READ) {
        return ZOIB_ESTALE;
    }
    if (length && !dst) {
        return ZOIB_EINVAL;
    }

    s.offset = offset;
    s.dst = (unsigned char *)dst;
    s.remain = offset < s.file->size ? min(length, s.file->size - offset) : 0;
    s.phase = FsPhase::ReadNext;
    return ZOIB_OK;
}

zoib_result zsd_fs_write(const void *owner, const void *src, unsigned length)
{
    zoib_result r = available(owner, 1);

    if (r != ZOIB_OK) {
        return r;
    }
    if (s.mode == ZSD_FS_READ) {
        return ZOIB_ESTALE;
    }
    if (length && !src) {
        return ZOIB_EINVAL;
    }
    if (length > ZFILE_MAX_SIZE - s.file->size - s.tail) {
        return ZOIB_ELIMIT;
    }

    s.src = (const unsigned char *)src;
    s.remain = length;
    s.phase = FsPhase::WriteNext;
    return ZOIB_OK;
}

zoib_result zsd_fs_close(const void *owner)
{
    zoib_result r = available(owner, 1);

    if (r != ZOIB_OK) {
        return r;
    }

    s.phase = FsPhase::Release;
    return ZOIB_OK;
}

static zoib_result finish(zoib_result status)
{
    if (s.dir) {
        fw_release_dir(s.dir);
        s.dir = 0;
    }

    if (!s.file) s.owner = 0;
    s.phase = FsPhase::Idle;
    return status;
}


/* FAT chain and directory checks */

static int valid_cluster(unsigned cluster)
{
    return cluster >= 2 && cluster < 0x0ffffff0u && cluster - 2 < s.volume->cluster_count &&
           (cluster >> 7) < s.volume->fat_sectors;
}

/* Require exactly the number of clusters implied by size. Since fw_next_cluster
 * is deterministic on the quiescent mounted FAT, this also rejects cycles. */
static int valid_file_chain(void)
{
    unsigned span = s.file->size;
    unsigned cluster = s.file->cluster;
    unsigned cluster_bytes = s.volume->cluster_sectors * SECTOR;

    if (!span) {
        return !cluster;
    }

    for (;;) {
        if (!valid_cluster(cluster)) {
            return 0;
        }

        cluster = fw_next_cluster(cluster);
        if (span <= cluster_bytes) {
            return cluster >= FAT_EOC;
        }

        span -= cluster_bytes;
    }
}

/* Use stock's shared cache and cluster lookup for a read-only identity check
 * of /ZOIB before creating or truncating anything. */
static zoib_result scan_sector(void)
{
    if (++s.scans > SCAN_SECTORS) {
        return ZOIB_ELIMIT;
    }

    s.lba = fw_cluster_lba(s.cluster) + s.in_cluster;
    arm(FsPhase::WaitScan);
    fw_cache_read(s.lba, cache_done);
    return ZOIB_OK;
}

static unsigned le(const unsigned char *p, unsigned n)
{
    unsigned v = 0;

    while (n) {
        v = (v << 8) | p[--n];
    }

    return v;
}

/* The 13 UCS-2 units of a VFAT slot. */
static const unsigned char offsets[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

/* VFAT checksum of the 11 bytes of a short slot. */
static unsigned sfn_sum(const unsigned char *e)
{
    unsigned sum = 0;

    for (unsigned i = 0; i < 11; ++i) {
        sum = (((sum >> 1) | ((sum & 1) << 7)) + e[i]) & 0xff;
    }

    return sum;
}

/* Stock 0x15700 takes the count of a chain from the ordinal byte of its
 * first slot, minus 0x40, and then takes that many entries without a check:
 * the slots, then the short slot. It places the low byte of each unit by its
 * own count, never by the ordinal, and does not test the checksum. Follow
 * that to know the display name that stock gives; the VFAT checks only
 * decide whether TRUNCATE may replace the file. */
#define NOWHERE 0xffffffffu

/* One byte of the display name at position p: a NUL ends the name, another
 * byte must equal s.name there, without ASCII case. */
static void feed(unsigned p, unsigned char c)
{
    if (!c) {
        s.end = min(s.end, p);
    } else if (p < s.bad &&
               (p >= s.length || zname_upper((char)c) != zname_upper(s.name[p]))) {
        s.bad = p;
    }
}

/* Unit i of a VFAT slot at position p. Stock shows only the low byte, so a
 * unit outside ASCII can show as an ASCII byte: keep that entry. */
static void feed_unit(const unsigned char *e, unsigned i, unsigned p)
{
    s.keep |= e[offsets[i] + 1] != 0;
    feed(p, e[offsets[i]]);
}

/* Name bytes in the first slot of a chain, as stock counts them: from unit 2
 * on, up to the unit before the first 0xffff; else 12 if the last unit is
 * 0, else 13. Stock also writes the unit after these over its NUL. */
static unsigned lfn_tail(const unsigned char *e)
{
    for (unsigned i = 2; i < 13; ++i) {
        if (le(e + offsets[i], 2) == 0xffff) {
            return i - 1;
        }
    }

    return le(e + offsets[12], 2) ? 13 : 12;
}

/* An entry that stock lists ends here. Stock omits hidden, system and volume
 * entries; a match with one of them still takes the name. A short slot that
 * a short name would duplicate takes the name too, whatever stock shows. */
static void candidate(const unsigned char *e, unsigned slot)
{
    unsigned attr = e[11];
    int named = s.end == s.length && s.bad >= s.end;

    if (s.end == NOWHERE) {
        s.unknown |= !(attr & 0x0e); /* stock reads past its name buffer */
    }
    if (s.slots == 1 && !named && same((const char *)e, s.key, 11)) {
        s.taken = 1;
    }
    if (!named) {
        return;
    }

    ++s.matches;
    if (s.keep || (attr & ~0x20u)) {
        s.taken = 1;
        return;
    }

    s.match_lba = s.lba;
    s.match_slot = slot;
    s.head = s.run;
    s.file_size = le(e + 28, 4);
    s.file_cluster = (le(e + 20, 2) << 16) | le(e + 26, 2);
}

static void scan_entry(const unsigned char *e, unsigned slot)
{
    if (s.left > 1) {
        --s.left;
        s.keep |= e[11] != 0x0f || e[0] != s.left || e[13] != s.sum;
        for (unsigned i = 0; i < 13; ++i) {
            feed_unit(e, i, (s.left - 1) * 13 + i);
        }
        return;
    }

    if (s.left) {
        s.left = 0;
        s.keep |= e[0] == 0xe5 || sfn_sum(e) != s.sum;
        candidate(e, slot);
        return;
    }

    if (e[0] == 0xe5) {
        return;
    }

    s.end = s.bad = NOWHERE;
    s.run = (struct slot_run){ s.lba, slot, s.cluster, s.in_cluster, 1 };
    if (e[11] == 0x0f) {
        unsigned n = (e[0] - 0x40u) & 0xff;
        unsigned tail = lfn_tail(e);

        s.run.slots = n + 1;
        s.left = n;
        s.sum = e[13];
        s.keep = (e[0] & 0xc0) != 0x40 || n > 20;
        for (unsigned i = 0; n && i <= tail && i < 13; ++i) {
            feed_unit(e, i, (n - 1) * 13 + i);
        }
        if (n && tail == 13) {
            feed(n * 13, 0);
        }
        return;
    }

    /* A short slot alone: the base, then for a file "." and the extension,
     * each up to the first space. */
    unsigned p = 0;

    s.keep = 0;
    for (unsigned i = 0; i < 8 && e[i] != ' '; ++i) {
        feed(p++, e[i]);
    }
    if (!(e[11] & 0x10)) {
        feed(p++, '.');
        for (unsigned i = 8; i < 11 && e[i] != ' '; ++i) {
            feed(p++, e[i]);
        }
    }
    feed(p, 0);
    candidate(e, slot);
}

/* The name is taken. TRUNCATE replaces exactly one regular file whose chain
 * passes every check, and only if no entry has a name we cannot know. */
static zoib_result replace_found(void)
{
    if (s.mode == ZSD_FS_CREATE || s.matches != 1 || s.taken || s.unknown) {
        return ZOIB_EEXIST;
    }
    if (s.file_size > ZFILE_MAX_SIZE) {
        return ZOIB_ELIMIT;
    }
    if ((s.file_cluster || s.file_size) && !valid_cluster(s.file_cluster)) {
        return ZOIB_EIO;
    }

    s.lba = s.match_lba;
    s.slot = s.match_slot;
    arm(FsPhase::WaitOpen);
    return submit(fw_fs_open(s.dir, s.name, file_done));
}

static zoib_result scan_done(int marker);

static zoib_result scan_entries(void)
{
    const unsigned char *e = fw_sd_cache;

    if (fw_sd_cache_lba != s.lba) {
        return quarantine();
    }

    for (unsigned i = 0; i < 16; ++i, e += 32) {
        if (!e[0]) {
            s.unknown |= s.left != 0; /* stock takes the end marker and reads on */
            s.slot = i;               /* stock create starts its run here */
            return scan_done(1);
        }
        scan_entry(e, i);
    }

    if (++s.in_cluster == s.volume->cluster_sectors) {
        s.in_cluster = 0;
        s.cluster = fw_next_cluster(s.cluster);
        if (s.cluster >= FAT_EOC) {
            /* No end marker: stock would extend /ZOIB with an unzeroed cluster. */
            return scan_done(0);
        }
        if (!valid_cluster(s.cluster)) {
            return ZOIB_EIO;
        }
    }

    return scan_sector();
}

/* The scan read the whole directory, up to an end marker if marker is set. */
static zoib_result scan_done(int marker)
{
    if (s.mode == ZSD_FS_REMOVE) {
        return s.matches ? replace_found() : ZOIB_ENOENT;
    }
    if (s.matches || s.taken) {
        return replace_found(); /* before the guard: EDIRFULL must not hide EEXIST */
    }
    if (!marker || !run_fits()) {
        return ZOIB_EDIRFULL;
    }

    /* Allocate the DMA sector before the first potentially mutating call. */
    s.sector = (unsigned char *)fw_alloc(2, SECTOR);
    if (!s.sector) {
        return ZOIB_ENOMEM;
    }

    arm(FsPhase::WaitCreate);
    return submit(fw_fs_create(s.dir, s.name, file_done));
}


/* Request completion */

static zoib_result list_entry(void)
{
    if (s.index == s.count) {
        if (s.entries) {
            fw_free(s.entries);
        }

        s.entries = 0;
        return finish(ZOIB_OK);
    }

    struct fw_entry *e = s.entries[s.index++];
    unsigned char mark = e->short_name[0];
    unsigned n = e->name ? zname_length(e->name) : 0;

    if (s.transferred < s.capacity && !e->is_dir && mark && mark != 0xe5 &&
        zname_ok(e->name, n) && zname_suffix(e->name, n, s.suffix)) {
        if (s.first) {
            --s.first;
        } else {
            copy(s.out->name, e->name, n);
            s.out->name[n] = 0;
            s.out++->size = e->size;
            ++s.transferred;
        }
    }

    fw_free(e->name);
    fw_free(e);
    return ZOIB_OK;
}

static zoib_result write_sector(FsPhase phase, unsigned len)
{
    s.offset = s.file->size;
    s.queued = len;
    arm(phase);
    return submit(fw_fs_write(s.file, s.offset, len, s.sector, 32, 4, 0, io_done));
}

static zoib_result release(zoib_result status)
{
    fw_release_file(s.file);
    s.file = 0;
    if (s.sector) {
        fw_free(s.sector);
        s.sector = 0;
    }

    s.tail = 0;
    return finish(status);
}

static zoib_result opened(void)
{
    s.transferred = s.file->size;
    s.tail = 0;
    return finish(ZOIB_OK);
}

/* REMOVE: mark the slots of s.head in the sector at s.head.lba. */
static zoib_result mark_sector(void)
{
    arm(FsPhase::WaitMark);
    fw_cache_read(s.head.lba, cache_written);
    return ZOIB_OK;
}

/* The file is empty. REMOVE goes on with the slots, as stock rename
 * 0x17114 does: from the first slot of the run, the short slot last. */
static zoib_result emptied(void)
{
    return s.mode == ZSD_FS_REMOVE ? mark_sector() : opened();
}

/* The slots must still be the run that the scan matched: name slots, then
 * the short slot of the open file, emptied. Mark them only then. A cache
 * read of the next sector writes this one first. */
static zoib_result mark_slots(void)
{
    unsigned char *e = (unsigned char *)fw_sd_cache + 32 * s.head.slot;
    unsigned n = min(s.head.slots, 16 - s.head.slot);

    if (s.status || fw_sd_cache_lba != s.head.lba) {
        return quarantine();
    }
    for (unsigned i = 0; i < n; ++i) {
        const unsigned char *x = e + 32 * i;
        int bad = !x[0] || x[0] == 0xe5;

        if (i + 1 < s.head.slots) {
            bad |= x[11] != 0x0f;
        } else {
            bad |= (x[11] & ~0x20u) || le(x + 20, 2) || le(x + 26, 2) || le(x + 28, 4) ||
                   s.head.lba != s.file->lba || s.head.slot + i != s.file->slot;
        }
        if (bad) {
            return quarantine();
        }
    }

    for (unsigned i = 0; i < n; ++i) {
        e[32 * i] = 0xe5;
    }
    fw_fs_dirty = 1;
    s.head.slots -= n;
    if (!s.head.slots) {
        arm(FsPhase::WaitFlush);
        fw_cache_flush(cache_written);
        return ZOIB_OK;
    }

    s.head.slot = 0;
    if (++s.head.in_cluster == s.volume->cluster_sectors) {
        s.head.in_cluster = 0;
        s.head.cluster = fw_next_cluster(s.head.cluster);
        if (!valid_cluster(s.head.cluster)) {
            return quarantine();
        }
    }
    s.head.lba = fw_cluster_lba(s.head.cluster) + s.head.in_cluster;
    return mark_sector();
}

static zoib_result poll_step(void)
{
    if (fw_ipend != 0x8000u) {
        return ZOIB_ESTALE;
    }

    FsPhase phase = s.phase;

    if (phase == FsPhase::Dead) {
        return ZOIB_EQUARANTINED;
    }
    if (phase == FsPhase::Idle) {
        return ZOIB_ESTALE;
    }
    if (phase == FsPhase::InitCard || phase == FsPhase::MountCard) return ZOIB_OK;
    if (phase == FsPhase::Initialized) {
        s.phase = FsPhase::MountCard;
        return ZOIB_OK;
    }
    if (phase == FsPhase::Recovered) {
        zoib_result r = s.recovery == ZOIB_OK ? start_dir(s.owner) : s.recovery;
        return r == ZOIB_OK || r == ZOIB_EQUARANTINED ? r : finish(r);
    }
    if (!same_card()) return quarantine();
    if (phase == FsPhase::ReadNext || phase == FsPhase::WriteNext || phase == FsPhase::Release ||
        phase == FsPhase::ListEntry) {
        if (zsd_busy() || fw_fs_dirty || !mounted()) {
            return quarantine();
        }
    } else {
        if (!s.done || zsd_busy()) {
            return cycles() - s.started >= CALLBACK_CYCLES ? quarantine() : ZOIB_OK;
        }

        barrier();
        if (fw_fs_dirty || !mounted()) {
            return quarantine();
        }
    }

    switch (phase) {
    case FsPhase::WaitDir:
        fw_release_dir(s.root);
        s.root = 0;
        s.dir = (struct fw_dir *)s.result;
        if (s.status || !s.dir) {
            return finish(s.status == 4 ? ZOIB_ENOENT : ZOIB_EIO);
        }

        s.cluster = s.dir->cluster;
        if (!valid_cluster(s.cluster)) {
            return finish(ZOIB_EIO);
        }

        if (s.op == FsOperation::OpenFile && s.mode == ZSD_FS_READ) {
            arm(FsPhase::WaitOpenRead);
            return submit(fw_fs_open(s.dir, s.name, file_done));
        }

        if (s.op == FsOperation::OpenFile) {
            s.scans = s.in_cluster = 0;
            s.left = s.matches = 0;
            s.taken = s.unknown = 0;
            return scan_sector();
        }

        if (!s.capacity) {
            return finish(ZOIB_OK);
        }

        arm(FsPhase::WaitList);
        return submit(fw_fs_list(s.dir, list_done));

    case FsPhase::WaitList:
        if (s.status || (!s.result && s.result_count)) {
            return quarantine();
        }

        s.entries = (struct fw_entry **)s.result;
        s.count = s.result_count;
        s.index = 0;
        s.phase = FsPhase::ListEntry;
        return ZOIB_OK;

    case FsPhase::ListEntry:
        return list_entry();

    case FsPhase::WaitScan: {
        zoib_result r = scan_entries();
        return r == ZOIB_OK || r == ZOIB_EQUARANTINED ? r : finish(r);
    }

    case FsPhase::WaitCreate: {
        s.file = (struct fw_file *)s.result;

        /* 0x149d8 is a clean pre-create display-name collision. */
        if (!s.file && s.status == 7) {
            fw_free(s.sector);
            s.sector = 0;
            return finish(ZOIB_EEXIST);
        }

        /* The short slot is the last of the run. */
        unsigned last = s.slot + s.slots - 1;

        if (s.status || !s.file || s.file->size || s.file->cluster ||
            s.file->lba != s.lba + (last >> 4) || s.file->slot != (last & 15)) {
            return quarantine();
        }

        return opened();
    }

    case FsPhase::WaitOpen:
        s.file = (struct fw_file *)s.result;
        if (s.status || !s.file || s.file->lba != s.lba || s.file->slot != s.slot ||
            s.file->size != s.file_size || s.file->cluster != s.file_cluster) {
            return quarantine();
        }

        s.sector = (unsigned char *)fw_alloc(2, SECTOR);
        if (!s.sector) {
            return release(ZOIB_ENOMEM);
        }
        if (!valid_file_chain()) {
            return release(ZOIB_EIO);
        }
        if (!s.file->size) { /* Preflight also verified that cluster is zero. */
            return emptied();
        }

        arm(FsPhase::WaitTruncate);
        return submit(fw_fs_truncate(s.file, io_done));

    /* Stock matched a display name, directories included, last match wins. */
    case FsPhase::WaitOpenRead:
        s.file = (struct fw_file *)s.result;
        if (!s.file) {
            /* 3 is "not found" (emulator, 2026-12-27); the lookup of /ZOIB uses 4. */
            return s.status ? finish(s.status == 3 ? ZOIB_ENOENT : ZOIB_EIO) : quarantine();
        }
        if (s.status) {
            return quarantine();
        }
        if (s.file->size > ZFILE_MAX_SIZE) {
            return release(ZOIB_ELIMIT);
        }
        if (s.file->slot >= SECTOR / 32) {
            return quarantine();
        }

        arm(FsPhase::WaitVerify);
        fw_cache_read(s.file->lba, cache_done);
        return ZOIB_OK;

    /* The slot must still be a live regular file with this size and chain:
     * refuse a directory, "..", or a deleted entry under an orphan LFN. */
    case FsPhase::WaitVerify: {
        const unsigned char *e = fw_sd_cache + 32 * s.file->slot;

        if (fw_sd_cache_lba != s.file->lba) {
            return quarantine();
        }
        if (!e[0] || e[0] == 0xe5 || (e[11] & ~0x21u) || le(e + 28, 4) != s.file->size ||
            ((le(e + 20, 2) << 16) | le(e + 26, 2)) != s.file->cluster) {
            return release(ZOIB_ENOENT);
        }
        if (!valid_file_chain()) {
            return release(ZOIB_EIO);
        }

        s.sector = (unsigned char *)fw_alloc(2, SECTOR);
        return s.sector ? opened() : release(ZOIB_ENOMEM);
    }

    case FsPhase::WaitTruncate:
        if (s.status || s.file->size || s.file->cluster || s.file->lba != s.lba ||
            s.file->slot != s.slot) {
            return quarantine();
        }

        return emptied();

    case FsPhase::WaitMark:
        return mark_slots();

    case FsPhase::WaitFlush:
        return s.status ? quarantine() : release(ZOIB_OK);

    case FsPhase::ReadNext:
        if (!s.remain) {
            return finish(ZOIB_OK);
        }

        arm(FsPhase::WaitRead);
        return submit(fw_fs_read(s.file, s.offset & ~(SECTOR - 1), SECTOR, s.sector, 32, 4, 0,
                                 io_done));

    case FsPhase::WaitRead: {
        if (s.status) {
            return quarantine();
        }

        unsigned skip = s.offset & (SECTOR - 1);
        unsigned n = min(s.remain, SECTOR - skip);

        copy(s.dst + s.transferred, s.sector + skip, n);
        s.offset += n;
        s.transferred += n;
        s.remain -= n;
        s.phase = FsPhase::ReadNext;
        return ZOIB_OK;
    }

    case FsPhase::WriteNext: {
        if (!s.remain) {
            return finish(ZOIB_OK);
        }

        unsigned n = min(SECTOR - s.tail, s.remain);

        copy(s.sector + s.tail, s.src + s.transferred, n);
        s.tail += n;
        s.transferred += n;
        s.remain -= n;
        return s.tail == SECTOR ? write_sector(FsPhase::WaitWrite, SECTOR) : ZOIB_OK;
    }

    case FsPhase::WaitWrite:
    case FsPhase::WaitTail:
        if (s.status || s.file->size != s.offset + s.queued) {
            return quarantine();
        }

        s.tail = 0;
        if (phase == FsPhase::WaitTail) {
            return release(ZOIB_OK);
        }

        s.phase = FsPhase::WriteNext;
        return ZOIB_OK;

    case FsPhase::Release:
        if (!s.tail) {
            return release(ZOIB_OK);
        }

        /* Stock extends to the logical count but DMA sees the entire sector. */
        for (unsigned i = s.tail; i < SECTOR; ++i) {
            s.sector[i] = 0;
        }

        return write_sector(FsPhase::WaitTail, s.tail);

    default:
        return quarantine();
    }
}

zoib_result zsd_fs_poll(const void *owner, unsigned *value, int *done)
{
    if (!done || !owner) return ZOIB_EINVAL;
    if (s.owner != owner) return ZOIB_ESTALE;

    zoib_result r = poll_step();
    if (r != ZOIB_OK) {
        return r;
    }

    *done = s.phase == FsPhase::Idle;
    if (*done && value) {
        *value = s.transferred;
    }
    return ZOIB_OK;
}
