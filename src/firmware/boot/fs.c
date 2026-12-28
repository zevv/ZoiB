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

#define SECTOR          512u
#define FAT_EOC         0x0ffffff8u
#define CALLBACK_CYCLES 800000000u
#define SCAN_SECTORS    128u

enum operation { ENUMERATE, OPEN_FILE };

enum phase {
    IDLE,
    INIT_CARD,
    INITIALIZED,
    MOUNT_CARD,
    RECOVERED,
    WAIT_DIR,
    WAIT_LIST,
    LIST_ENTRY,
    WAIT_SCAN,
    WAIT_OPEN,
    WAIT_OPEN_READ,
    WAIT_VERIFY,
    WAIT_CREATE,
    WAIT_TRUNCATE,
    READ_NEXT,
    WAIT_READ,
    WRITE_NEXT,
    WAIT_WRITE,
    WAIT_TAIL,
    RELEASE,
    DEAD
};

enum lfn { LFN_NONE, LFN_SINGLE, LFN_REJECT };

/* One lease across all packages, including the idle gaps between file ops. */
static struct {
    const void *owner;
    unsigned generation;
    const unsigned *fat;
    zoib_result recovery;
    enum operation op;
    enum phase phase;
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

    char name[ZSD_FS_NAME_SIZE]; /* stock keeps the pointer until its callback */
    char key[11];             /* padded DOS name, CREATE and TRUNCATE */
    char suffix[ZSD_FS_NAME_SIZE];
    struct fw_entry **entries;
    zsd_fs_entry *out;
    unsigned count;
    unsigned index;
    unsigned first;
    unsigned capacity;

    /* Directory scan and the file identified by the matching entry. */
    unsigned cluster;
    unsigned lba;
    unsigned slot;
    unsigned scans;
    unsigned in_cluster;
    unsigned file_size;
    unsigned file_cluster;
    enum lfn lfn;
    unsigned char lfn_slot[32];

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
    ++generation;
    fw_sd_abort(arg);
}

#ifndef ZOIB_HOST
static unsigned cycles(void)
{
    unsigned c;

    __asm__ volatile("%0 = CYCLES;" : "=d"(c));
    return c;
}

static void barrier(void) { __asm__ volatile("ssync;" : : : "memory"); }
#endif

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
    s.phase = DEAD;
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
    if (s.phase == DEAD) return ZOIB_EQUARANTINED;
    if (s.phase != IDLE || (s.owner && owner != s.owner)) return ZOIB_EBUSY;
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
    if (s.phase != INIT_CARD && s.phase != MOUNT_CARD) return;
    s.recovery = ZOIB_ENOTREADY;
    if (s.generation == generation && present()) {
        if (zsd_busy() || fw_fs_dirty) {
            s.recovery = ZOIB_EBUSY;
        } else if (mounted()) {
            s.recovery = ZOIB_OK; /* stock browser got there first */
        } else if (s.phase == INIT_CARD) {
            if (fw_fs_ready) fw_fs_unmount();
            fw_sd_init(1, 3);
            if (s.generation == generation && present() && fw_sd_state == 4) {
                s.phase = INITIALIZED;
                return;
            }
        } else if (fw_sd_state == 4) {
            fw_fs_mount();
            if (mounted()) s.recovery = ZOIB_OK;
        }
    }
    s.phase = RECOVERED;
}

static void copy(void *dst, const void *src, unsigned len)
{
    unsigned char *d = dst;
    const unsigned char *p = src;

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

/* Parsed uppercase, padded DOS name used only for identity checks. */
static int short_key(const char *name, char key[11], char text[ZSD_FS_NAME_SIZE])
{
    static const char extra[] = "!#$%&'()-@^_`{}~";
    unsigned start = 0;
    unsigned pos = 0;
    unsigned i = 0;
    unsigned limit = 8;

    if (!name) {
        return 0;
    }

    for (unsigned j = 0; j < 11; ++j) {
        key[j] = ' ';
    }

    for (; i < ZSD_FS_NAME_SIZE; ++i) {
        char c = name[i];

        if (!c) {
            break;
        }

        if (c == '.') {
            if (!pos || start) {
                return 0;
            }

            start = pos = 8;
            limit = 11;
        } else {
            if (c >= 'a' && c <= 'z') {
                c -= 'a' - 'A';
            }

            const char *p = extra;

            while (*p && *p != c) {
                ++p;
            }

            if (pos == limit || (!*p && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9'))) {
                return 0;
            }

            key[pos++] = c;
        }

        text[i] = c;
    }

    if (i == ZSD_FS_NAME_SIZE) {
        return 0;
    }

    if (pos == start) {
        return 0;
    }

    for (; i < ZSD_FS_NAME_SIZE; ++i) {
        text[i] = 0;
    }

    return 1;
}


/* Stock callbacks */

static void arm(enum phase phase)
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
    arm(WAIT_DIR);
    return submit(fw_fs_resolve(s.root, "ZOIB", dir_done));
}

static zoib_result begin(const void *owner, enum operation op)
{
    zoib_result r = zsd_watch();
    if (r != ZOIB_OK) return r;
    s.generation = generation;
    if (!present()) return ZOIB_ENOTREADY;
    s.op = op;
    if (mounted()) return start_dir(owner);
    s.owner = owner;
    s.phase = INIT_CARD;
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
    if ((capacity && !entries) || n == ZSD_FS_NAME_SIZE) {
        return ZOIB_EINVAL;
    }

    copy(s.suffix, suffix ? suffix : "", n + 1);

    s.out = entries;
    s.capacity = capacity;
    s.first = first;
    return begin(owner, ENUMERATE);
}

static int creatable(void)
{
    return s.key[8] != ' ' && fw_fs_short(s.name);
}

zoib_result zsd_fs_open(const void *owner, const char *name, zsd_fs_mode mode)
{
    if (mode != ZSD_FS_READ && mode != ZSD_FS_CREATE && mode != ZSD_FS_TRUNCATE) {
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

    if (n == ZSD_FS_NAME_SIZE) {
        return ZOIB_ELIMIT;
    }
    if (mode == ZSD_FS_READ) {
        if (!zname_ok(name, n)) {
            return ZOIB_EINVAL;
        }
        copy(s.name, name, n + 1);
    } else if (!short_key(name, s.key, s.name) || (mode == ZSD_FS_CREATE && !creatable())) {
        return ZOIB_EINVAL;
    }

    s.mode = mode;
    return begin(owner, OPEN_FILE);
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
    s.dst = dst;
    s.remain = offset < s.file->size ? min(length, s.file->size - offset) : 0;
    s.phase = READ_NEXT;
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
    if (length > ZSD_FS_MAX_SIZE - s.file->size - s.tail) {
        return ZOIB_ELIMIT;
    }

    s.src = src;
    s.remain = length;
    s.phase = WRITE_NEXT;
    return ZOIB_OK;
}

zoib_result zsd_fs_close(const void *owner)
{
    zoib_result r = available(owner, 1);

    if (r != ZOIB_OK) {
        return r;
    }

    s.phase = RELEASE;
    return ZOIB_OK;
}

static zoib_result finish(zoib_result status)
{
    if (s.dir) {
        fw_release_dir(s.dir);
        s.dir = 0;
    }

    if (!s.file) s.owner = 0;
    s.phase = IDLE;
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

/* Use stock's shared cache and cluster lookup for a read-only identity check.
 * Stock omits hidden/system entries and may display an LFN instead of its DOS
 * alias. Verify the real short slot before creating or truncating anything. */
static zoib_result scan_sector(void)
{
    if (++s.scans > SCAN_SECTORS) {
        return ZOIB_ELIMIT;
    }

    s.lba = fw_cluster_lba(s.cluster) + s.in_cluster;
    arm(WAIT_SCAN);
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

/* Only a single properly attached VFAT slot that preserves short-name case
 * is eligible. Keep that spelling for stock lookup, not as a new alias. */
static int case_lfn_name(const unsigned char *e)
{
    static const unsigned char offsets[] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    unsigned sum = 0;

    for (unsigned i = 0; i < 11; ++i) {
        sum = (((sum >> 1) | ((sum & 1) << 7)) + e[i]) & 0xff;
    }

    if (s.lfn_slot[13] != sum) {
        return 0;
    }

    unsigned len = 0;

    while (s.name[len]) {
        ++len;
    }

    for (unsigned i = 0; i < sizeof offsets; ++i) {
        unsigned c = le(s.lfn_slot + offsets[i], 2);
        unsigned upper = c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;

        if (upper != (i < len ? (unsigned char)s.name[i] : i == len ? 0u : 0xffffu)) {
            return 0;
        }
        if (i < len) {
            s.name[i] = c;
        }
    }

    return 1;
}

static zoib_result scan_entries(void)
{
    const unsigned char *e = fw_sd_cache;

    if (fw_sd_cache_lba != s.lba) {
        return quarantine();
    }

    for (unsigned i = 0; i < 16; ++i, e += 32) {
        if (!e[0]) {
            goto absent;
        }

        if (e[0] == 0xe5) {
            s.lfn = LFN_NONE;
            continue;
        }

        unsigned attr = e[11];

        if ((attr & 0x3f) == 0x0f) {
            if (s.lfn == LFN_NONE && e[0] == 0x41 && attr == 0x0f && !e[12] &&
                !le(e + 26, 2)) {
                copy(s.lfn_slot, e, sizeof(s.lfn_slot));
                s.lfn = LFN_SINGLE;
            } else {
                s.lfn = LFN_REJECT;
            }

            continue;
        }

        if (same((const char *)e, s.key, 11)) {
            if (s.mode == ZSD_FS_CREATE) {
                return ZOIB_EEXIST;
            }

            if ((attr & ~0x20u) ||
                (s.lfn != LFN_NONE && (s.lfn != LFN_SINGLE || !case_lfn_name(e)))) {
                return ZOIB_EINVAL;
            }

            s.slot = i;
            s.file_size = le(e + 28, 4);
            s.file_cluster = (le(e + 20, 2) << 16) | le(e + 26, 2);
            if (s.file_size > ZSD_FS_MAX_SIZE) {
                return ZOIB_ELIMIT;
            }
            if ((s.file_cluster || s.file_size) && !valid_cluster(s.file_cluster)) {
                return ZOIB_EIO;
            }

            if (s.lfn == LFN_NONE && s.key[8] == ' ') {
                unsigned n = 0;

                while (s.name[n]) {
                    ++n;
                }

                s.name[n] = '.'; /* Match the string used by stock lookup. */
            }

            arm(WAIT_OPEN);
            return submit(fw_fs_open(s.dir, s.name, file_done));
        }

        /* A hidden LFN could itself shadow a requested short spelling. Stock
         * would omit it; conservatively refuse create rather than add an alias. */
        if (s.lfn != LFN_NONE && (attr & 6u)) {
            return ZOIB_EINVAL;
        }

        s.lfn = LFN_NONE;
    }

    if (++s.in_cluster == s.volume->cluster_sectors) {
        s.in_cluster = 0;
        s.cluster = fw_next_cluster(s.cluster);
        if (s.cluster >= FAT_EOC) {
            goto absent;
        }
        if (!valid_cluster(s.cluster)) {
            return ZOIB_EIO;
        }
    }

    return scan_sector();

absent:
    if (!creatable()) {
        return ZOIB_EINVAL;
    }

    /* Allocate the DMA sector before the first potentially mutating call. */
    s.sector = fw_alloc(2, SECTOR);
    if (!s.sector) {
        return ZOIB_ENOMEM;
    }

    arm(WAIT_CREATE);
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

static zoib_result write_sector(enum phase phase, unsigned len)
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

static zoib_result poll_step(void)
{
    if (fw_ipend != 0x8000u) {
        return ZOIB_ESTALE;
    }

    enum phase phase = s.phase;

    if (phase == DEAD) {
        return ZOIB_EQUARANTINED;
    }
    if (phase == IDLE) {
        return ZOIB_ESTALE;
    }
    if (phase == INIT_CARD || phase == MOUNT_CARD) return ZOIB_OK;
    if (phase == INITIALIZED) {
        s.phase = MOUNT_CARD;
        return ZOIB_OK;
    }
    if (phase == RECOVERED) {
        zoib_result r = s.recovery == ZOIB_OK ? start_dir(s.owner) : s.recovery;
        return r == ZOIB_OK || r == ZOIB_EQUARANTINED ? r : finish(r);
    }
    if (!same_card()) return quarantine();
    if (phase == READ_NEXT || phase == WRITE_NEXT || phase == RELEASE ||
        phase == LIST_ENTRY) {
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
    case WAIT_DIR:
        fw_release_dir(s.root);
        s.root = 0;
        s.dir = s.result;
        if (s.status || !s.dir) {
            return finish(s.status == 4 ? ZOIB_ENOENT : ZOIB_EIO);
        }

        s.cluster = s.dir->cluster;
        if (!valid_cluster(s.cluster)) {
            return finish(ZOIB_EIO);
        }

        if (s.op == OPEN_FILE && s.mode == ZSD_FS_READ) {
            arm(WAIT_OPEN_READ);
            return submit(fw_fs_open(s.dir, s.name, file_done));
        }

        if (s.op == OPEN_FILE) {
            s.scans = s.in_cluster = 0;
            s.lfn = LFN_NONE;
            return scan_sector();
        }

        if (!s.capacity) {
            return finish(ZOIB_OK);
        }

        arm(WAIT_LIST);
        return submit(fw_fs_list(s.dir, list_done));

    case WAIT_LIST:
        if (s.status || (!s.result && s.result_count)) {
            return quarantine();
        }

        s.entries = s.result;
        s.count = s.result_count;
        s.index = 0;
        s.phase = LIST_ENTRY;
        return ZOIB_OK;

    case LIST_ENTRY:
        return list_entry();

    case WAIT_SCAN: {
        zoib_result r = scan_entries();
        return r == ZOIB_OK || r == ZOIB_EQUARANTINED ? r : finish(r);
    }

    case WAIT_CREATE:
        s.file = s.result;

        /* 0x149d8 is a clean pre-create display-name collision. */
        if (!s.file && s.status == 7) {
            fw_free(s.sector);
            s.sector = 0;
            return finish(ZOIB_EEXIST);
        }

        if (s.status || !s.file || s.file->size || s.file->cluster) {
            return quarantine();
        }

        return opened();

    case WAIT_OPEN:
        s.file = s.result;
        if (s.status || !s.file || s.file->lba != s.lba || s.file->slot != s.slot ||
            s.file->size != s.file_size || s.file->cluster != s.file_cluster) {
            return quarantine();
        }

        s.sector = fw_alloc(2, SECTOR);
        if (!s.sector) {
            return release(ZOIB_ENOMEM);
        }
        if (!valid_file_chain()) {
            return release(ZOIB_EIO);
        }
        if (!s.file->size) { /* Preflight also verified that cluster is zero. */
            return opened();
        }

        arm(WAIT_TRUNCATE);
        return submit(fw_fs_truncate(s.file, io_done));

    /* Stock matched a display name, directories included, last match wins. */
    case WAIT_OPEN_READ:
        s.file = s.result;
        if (!s.file) {
            /* 3 is "not found" (emulator, 2026-12-27); the lookup of /ZOIB uses 4. */
            return s.status ? finish(s.status == 3 ? ZOIB_ENOENT : ZOIB_EIO) : quarantine();
        }
        if (s.status) {
            return quarantine();
        }
        if (s.file->size > ZSD_FS_MAX_SIZE) {
            return release(ZOIB_ELIMIT);
        }
        if (s.file->slot >= SECTOR / 32) {
            return quarantine();
        }

        arm(WAIT_VERIFY);
        fw_cache_read(s.file->lba, cache_done);
        return ZOIB_OK;

    /* The slot must still be a live regular file with this size and chain:
     * refuse a directory, "..", or a deleted entry under an orphan LFN. */
    case WAIT_VERIFY: {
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

        s.sector = fw_alloc(2, SECTOR);
        return s.sector ? opened() : release(ZOIB_ENOMEM);
    }

    case WAIT_TRUNCATE:
        if (s.status || s.file->size || s.file->cluster || s.file->lba != s.lba ||
            s.file->slot != s.slot) {
            return quarantine();
        }

        return opened();

    case READ_NEXT:
        if (!s.remain) {
            return finish(ZOIB_OK);
        }

        arm(WAIT_READ);
        return submit(fw_fs_read(s.file, s.offset & ~(SECTOR - 1), SECTOR, s.sector, 32, 4, 0,
                                 io_done));

    case WAIT_READ: {
        if (s.status) {
            return quarantine();
        }

        unsigned skip = s.offset & (SECTOR - 1);
        unsigned n = min(s.remain, SECTOR - skip);

        copy(s.dst + s.transferred, s.sector + skip, n);
        s.offset += n;
        s.transferred += n;
        s.remain -= n;
        s.phase = READ_NEXT;
        return ZOIB_OK;
    }

    case WRITE_NEXT: {
        if (!s.remain) {
            return finish(ZOIB_OK);
        }

        unsigned n = min(SECTOR - s.tail, s.remain);

        copy(s.sector + s.tail, s.src + s.transferred, n);
        s.tail += n;
        s.transferred += n;
        s.remain -= n;
        return s.tail == SECTOR ? write_sector(WAIT_WRITE, SECTOR) : ZOIB_OK;
    }

    case WAIT_WRITE:
    case WAIT_TAIL:
        if (s.status || s.file->size != s.offset + s.queued) {
            return quarantine();
        }

        s.tail = 0;
        if (phase == WAIT_TAIL) {
            return release(ZOIB_OK);
        }

        s.phase = WRITE_NEXT;
        return ZOIB_OK;

    case RELEASE:
        if (!s.tail) {
            return release(ZOIB_OK);
        }

        /* Stock extends to the logical count but DMA sees the entire sector. */
        for (unsigned i = s.tail; i < SECTOR; ++i) {
            s.sector[i] = 0;
        }

        return write_sector(WAIT_TAIL, s.tail);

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

    *done = s.phase == IDLE;
    if (*done && value) {
        *value = s.transferred;
    }
    return ZOIB_OK;
}
