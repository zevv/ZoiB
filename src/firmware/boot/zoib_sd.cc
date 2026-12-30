/* Read the boot image and packages from the stock FAT32 mount. */

#include "zoib_sd.h"

#ifndef ZOIB_SD_MONITOR
#define ZOIB_FIXED_ADDRESSES /* Preserve the R1 flash reader byte-for-byte. */
#endif
#include "zoia.h"

#ifdef ZOIB_SD_TEST
#include "zoia_sd.h"
#endif

/* ZOIA 5.41 SD interface. Mount at 0x123e8
 * builds this record at *0x01002eb0, then loads FAT #1 into SDRAM.
 * Use its geometry, cluster mapping and FAT traversal, and the same
 * one-sector reader used by mount (0x119b8 -> 0x1fbf8). Only the exact
 * short-name entry search is local: no async UI jobs, handles, cached
 * directory sectors, current-directory changes or FAT writes.
 */
enum {
    SECTOR = 512,
    ENTRY = 32,
    SD_READY = 4,
    FAT_EOC = 0x0ffffff8,
    DIR_SECTORS = 256  /* Per directory: at most 4096 short-name slots. */
};

#if defined(ZOIB_SD_MONITOR) && defined(ZOIB_SD_TEST)
/* Native tests substitute only the stock mount/ABI and verified DMA boundary. */
extern const struct fw_volume *zoib_sd_test_volume(void);
extern unsigned zoib_sd_test_lba(unsigned cluster);
extern unsigned zoib_sd_test_next(unsigned cluster);
extern int zoib_sd_test_sector(unsigned lba, unsigned *buf);

#define MOUNTED_VOLUME (zoib_sd_test_volume())
#define CLUSTER_LBA    zoib_sd_test_lba
#define NEXT_CLUSTER   zoib_sd_test_next
#define read_sector    zoib_sd_test_sector
#else
#define MOUNTED_VOLUME fw_sd_volume
#define CLUSTER_LBA    fw_cluster_lba
#define NEXT_CLUSTER   fw_next_cluster

/* The single boot caller owns the request. The ISR only marks completion;
 * it neither re-enters the reader nor references the caller's stack. */
static volatile unsigned sector_done = 0;

static void sector_complete(void)
{
    sector_done = 1;
}

static unsigned cycles(void)
{
    unsigned n;

    __asm__ volatile("%0 = CYCLES;" : "=d"(n));
    return n;
}

static int read_sector(unsigned lba, unsigned *buf)
{
    /* 0x1fbf8 can return without issuing a request. fw_dma4_curr_addr
     * could still point past this same scratch from the previous read.
     * 0x1f630 clears the request then calls back before boot resumes.
     * Require that fresh callback as well as media state and DMA progress.
     */
    if (fw_sd_state != SD_READY || fw_sd_request)
        return -1;

    sector_done = 0;
    __asm__ volatile("ssync;" : : : "memory");

    const unsigned start = cycles();

    fw_sd_sector(lba, buf, sector_complete);

    while (__builtin_expect(!!fw_sd_request, 1) && cycles() - start <= 500000000u)
        ;

    if (!fw_sd_request) {
        if (!sector_done)
            return -1;  /* Stock refused the request or already stopped DMA. */
        if (fw_sd_state == SD_READY && fw_dma4_curr_addr == (unsigned)buf + SECTOR) {
            /* Scratch is on the uncached L1 SRAM boot stack. Order its
             * loads after completion in both hardware and the compiler. */
            __asm__ volatile("ssync;" : : : "memory");
            return 0;
        }
    }

    /* Expired or DMA completion could not be verified. Stop DMA/RSI
     * before unwinding buf; retire the watchdog that can retry (0x1fb1c). */
    unsigned mask;

    __asm__ volatile("cli %0;" : "=d"(mask) : : "memory");
    fw_sd_abort(0);
    fw_sd_watchdog = 0;
    fw_sd_request = 0;
    __asm__ volatile("ssync; sti %0;" : : "d"(mask) : "memory");
    return -1;
}
#endif


/* FAT32 directory and cluster access */

static int valid_cluster(const struct fw_volume *v, unsigned cluster)
{
    return cluster >= 2 && cluster < 0x0ffffff0u && cluster - 2 < v->cluster_count &&
           (cluster >> 7) < v->fat_sectors;
}

static unsigned le16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

#ifndef ZOIB_SD_MONITOR


/* Boot image */

/* Result: 1 found (sector left in scratch), 0 absent, -1 bad chain/I/O/budget. */
static int find_entry(const struct fw_volume *v, unsigned *scratch, unsigned cluster,
                      const char *name, unsigned kind, const unsigned char **entry)
{
    unsigned remaining = DIR_SECTORS;

    do {
        if (!valid_cluster(v, cluster))
            return -1;

        unsigned lba = CLUSTER_LBA(cluster);

        for (unsigned s = 0; s < v->cluster_sectors; ++s) {
            if (!remaining-- || read_sector(lba + s, scratch) < 0)
                return -1;

            const unsigned char *p = (const unsigned char *)scratch;

            for (unsigned off = 0; off < SECTOR; off += ENTRY, p += ENTRY) {
                if (!p[0])
                    return 0;
                if ((p[11] & 0x18) != kind)
                    continue;

                unsigned i = 0;

                while (i < 11 && p[i] == (unsigned char)name[i])
                    ++i;

                if (i == 11) {
                    *entry = p;
                    return 1;
                }
            }
        }

        cluster = NEXT_CLUSTER(cluster);
    } while (cluster < FAT_EOC);
    return 0;
}
#endif

static unsigned entry_cluster(const unsigned char *entry)
{
    return ((le16(entry + 20) & 0xfffu) << 16) | le16(entry + 26);
}

#ifndef ZOIB_SD_MONITOR
int zoib_sd_read(void *dst, unsigned capacity)
{
    const char *const name = "BOOT    ZBX";

    const struct fw_volume *v = MOUNTED_VOLUME;

    if (!v || !dst || v->sector_bytes != SECTOR || !v->fat)
        return -1;

    const unsigned spc = v->cluster_sectors;

    if (!spc || spc > 128 || (spc & (spc - 1)) || v->data_lba < v->partition_lba ||
        v->total_sectors > ~0u - v->partition_lba)
        return -1;

    const unsigned data_off = v->data_lba - v->partition_lba;

    if (data_off >= v->total_sectors)
        return -1;

    unsigned data_clusters = v->total_sectors - data_off;

    for (unsigned n = spc; n > 1; n >>= 1)
        data_clusters >>= 1;

    if (v->cluster_count > data_clusters)
        return -1;

    unsigned scratch[SECTOR / sizeof(unsigned)];  /* word-aligned for DMA4 */
    const unsigned char *entry;
    int found = find_entry(v, scratch, v->root_cluster, "ZOIB       ", 0x10, &entry);

    if (found <= 0)
        return found;

    found = find_entry(v, scratch, entry_cluster(entry), name, 0, &entry);
    if (found <= 0)
        return found;

    const unsigned size = le16(entry + 28) | le16(entry + 30) << 16;

    if (!size || size > capacity || size > 0x7fffffffu)
        return -1;

    const unsigned first = entry_cluster(entry);
    const unsigned cluster_bytes = spc * SECTOR;
    unsigned cluster = first;

    /* Validate length against the whole chain before writing dst. An
     * early EOC, a cycle, an invalid cluster or an extra tail fails.
     */
    for (unsigned span = size;; span -= cluster_bytes) {
        if (!valid_cluster(v, cluster))
            return -1;

        cluster = NEXT_CLUSTER(cluster);
        if (span <= cluster_bytes)
            break;
    }

    if (cluster < FAT_EOC)
        return -1;

    unsigned char *out = (unsigned char *)dst;
    unsigned left = size;

    cluster = first;

    for (;;) {
        unsigned lba = CLUSTER_LBA(cluster);

        for (unsigned s = 0; s < spc; ++s) {
            /* Operand order keeps the stage0 reader byte-identical to R2. */
            unsigned block;
            __asm__("%0 = %1 + %2;" : "=d"(block) : "d"(s), "d"(lba));
            if (read_sector(block, scratch) < 0)
                return -1;

            unsigned count = left < SECTOR ? left : (unsigned)SECTOR;
            const unsigned char *in = (const unsigned char *)scratch;

            for (unsigned i = 0; i < count; ++i)
                *out++ = in[i];

            left -= count;
            if (!left)
                return (int)size;
        }

        cluster = NEXT_CLUSTER(cluster);
    }
}
#else


/* Package discovery */

static const struct fw_volume *mounted_volume(void)
{
    const struct fw_volume *v = MOUNTED_VOLUME;

    if (!v || v->sector_bytes != SECTOR || !v->fat)
        return 0;

    unsigned spc = v->cluster_sectors;

    if (!spc || spc > 128 || (spc & (spc - 1)) || v->data_lba < v->partition_lba ||
        v->total_sectors > ~0u - v->partition_lba)
        return 0;

    const unsigned data_off = v->data_lba - v->partition_lba;

    if (data_off >= v->total_sectors)
        return 0;

    unsigned data_clusters = v->total_sectors - data_off;

    for (; spc > 1; spc >>= 1)
        data_clusters >>= 1;

    return v->cluster_count <= data_clusters ? v : 0;
}

/* The SFN basename has the width of a package name. */
static unsigned short_basename(const unsigned char *p, struct zpk_name *name)
{
    unsigned n = 0;

    while (n < ZPK_NAME_SIZE && p[n] != ' ') {
        unsigned c = p[n];

        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;

        ++n;
    }

    if (!n)
        return 0;

    for (unsigned i = n; i < ZPK_NAME_SIZE; ++i)
        if (p[i] != ' ')
            return 0;

    for (unsigned i = 0; i < ZPK_NAME_SIZE; ++i)
        name->text[i] = i < n ? (char)p[i] : 0;

    return n;
}

/* A single VFAT slot may preserve case for an otherwise exact SFN.
 * Compare to the already eligible short name; never use the slot as a name. */
static int case_lfn_matches(const unsigned char *lfn, const unsigned char *sfn, unsigned stem)
{
    static const unsigned char offsets[] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    unsigned sum = 0;

    for (unsigned i = 0; i < 11; ++i)
        sum = (((sum >> 1) | ((sum & 1) << 7)) + sfn[i]) & 0xff;

    if (lfn[13] != sum)
        return 0;

    /* The only permitted SFNs have no extension (ZOIB) or exactly ZPK. */
    const unsigned len = stem + (sfn[8] == ' ' ? 0 : 4);

    for (unsigned i = 0; i < sizeof offsets; ++i) {
        unsigned c = le16(lfn + offsets[i]);

        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';

        unsigned expected;

        if (i < stem)
            expected = sfn[i];
        else if (i < len)
            expected = i == stem ? '.' : sfn[7 + i - stem];
        else
            expected = i == len ? 0 : 0xffff;
        if (c != expected)
            return 0;
    }

    return 1;
}

/* FAT-only preflight: bound the entire allocation and rule out repeats
 * before the one-pass sector scan. The first zero slot is the logical end. */
static zoib_result scan_directory(const struct fw_volume *v, unsigned *scratch, unsigned cluster,
                                  zoib_sd_visit_fn visit, void *context, unsigned *dir,
                                  unsigned *tail, unsigned *out)
{
    const unsigned spc = v->cluster_sectors;
    unsigned walked = 0;
    unsigned checkpoint = cluster;
    unsigned next = cluster;
    unsigned last;

    do {
        if (walked == v->cluster_count || !valid_cluster(v, next)) {
            return ZOIB_EBADMSG;
        }

        last = next;
        next = NEXT_CLUSTER(next);
        if (next == checkpoint) {
            return ZOIB_EBADMSG;
        }

        /* Brent's cycle test: retain a checkpoint at powers of two. */
        ++walked;
        if (!(walked & (walked - 1))) {
            checkpoint = next;
        }
    } while (next < FAT_EOC);

    /* Intersecting FAT chains share a tail. Never consider root sectors as
     * /ZOIB package slots, even if a corrupt directory points into root. */
    if (*tail == last) {
        return ZOIB_EBADMSG;
    }

    *tail = last;

    enum { LFN_NONE, LFN_SINGLE, LFN_REJECT } lfn = LFN_NONE;

    unsigned char slot[ENTRY];
    unsigned count = 0;
    unsigned seen = 0;

    do {
        const unsigned lba = CLUSTER_LBA(cluster);

        for (unsigned s = 0; s < spc; ++s) {
            if (read_sector(lba + s, scratch) < 0) {
                return ZOIB_EIO;
            }

            const unsigned char *p = (const unsigned char *)scratch;

            for (unsigned off = 0; off < SECTOR; off += ENTRY, p += ENTRY) {
                if (!p[0]) {
                    goto done;
                }

                const unsigned attr = p[11];

                if (p[0] != 0xe5 && (attr & 0x3f) == 0x0f) {
                    /* LAST_LONG_ENTRY | 1 starts a new single-slot sequence.
                     * Any preceding LFN slots are orphans, not part of this name. */
                    if (p[0] == 0x41 && attr == 0x0f && !p[12] && !le16(p + 26)) {
                        /* Scratch is overwritten at sector/cluster boundaries. */
                        for (unsigned i = 0; i < ENTRY; ++i)
                            slot[i] = p[i];

                        lfn = LFN_SINGLE;
                    } else {
                        lfn = LFN_REJECT;
                    }

                    continue;
                }

                const unsigned pending = lfn;

                lfn = LFN_NONE;
                if (p[0] == 0xe5 || (attr & 0x08)) {
                    continue; /* deleted or volume label */
                }
                if (!visit) {
                    const char *root_name = "ZOIB       ";
                    unsigned i = 0;

                    while (i < 11 && p[i] == (unsigned char)root_name[i]) {
                        ++i;
                    }

                    if (i != 11) {
                        continue;
                    }
                    if (seen++) {
                        return ZOIB_EEXIST;
                    }
                    if ((attr & 0x10) && !(attr & ~0x31u) &&
                        (pending == LFN_NONE ||
                         (pending == LFN_SINGLE && case_lfn_matches(slot, p, 4)))) {
                        *dir = entry_cluster(p);
                        count = 1;
                    }
                } else if (pending != LFN_REJECT && !(attr & ~0x21u) && p[8] == 'Z' &&
                           p[9] == 'P' && p[10] == 'K') {
                    struct zoib_sd_file file;
                    const unsigned stem = short_basename(p, &file.name);

                    if (!stem || (pending == LFN_SINGLE && !case_lfn_matches(slot, p, stem))) {
                        continue;
                    }
                    if (count == ~0u) {
                        return ZOIB_ELIMIT;
                    }

                    file.first_cluster = entry_cluster(p);
                    file.size = le16(p + 28) | le16(p + 30) << 16;
                    const zoib_result result = visit(context, &file);
                    if (result != ZOIB_OK) {
                        return result;
                    }
                    ++count;
                }
            }
        }

        cluster = NEXT_CLUSTER(cluster);
    } while (cluster < FAT_EOC);

done:
    *out = count;
    return ZOIB_OK;
}

zoib_result zoib_sd_discover(zoib_sd_visit_fn visit, void *context, unsigned *out)
{
    if (!visit || !out) {
        return ZOIB_EINVAL;
    }

    const struct fw_volume *v = mounted_volume();

    if (!v) {
        return ZOIB_ENOTREADY;
    }

    unsigned scratch[SECTOR / sizeof(unsigned)]; /* word-aligned, uncached boot stack */
    unsigned dir;
    unsigned tail = 0;
    unsigned count;
    zoib_result result = scan_directory(v, scratch, v->root_cluster, 0, 0, &dir, &tail, &count);
    if (result != ZOIB_OK) {
        return result;
    }
    if (count) {
        result = scan_directory(v, scratch, dir, visit, context, 0, &tail, &count);
        if (result != ZOIB_OK) {
            return result;
        }
    }
    *out = count;
    return ZOIB_OK;
}


/* Package reads */

static int valid_file_chain(const struct fw_volume *v, unsigned first, unsigned length,
                            int require_eoc)
{
    const unsigned cluster_bytes = v->cluster_sectors * SECTOR;
    unsigned cluster = first;
    unsigned hops = 0;

    for (;;) {
        if (!valid_cluster(v, cluster)) {
            return 0;
        }
        if (length <= cluster_bytes) {
            break;
        }
        length -= cluster_bytes;
        cluster = NEXT_CLUSTER(cluster);
        ++hops;
    }

    if (require_eoc) {
        return NEXT_CLUSTER(cluster) >= FAT_EOC;
    }

    /* A repeat anywhere in this deterministic walk means the final cluster
     * also occurred earlier. Check for it without following the last link. */
    for (; hops; --hops) {
        if (first == cluster) {
            return 0;
        }
        first = NEXT_CLUSTER(first);
    }
    return 1;
}

static zoib_result read_exact(const struct fw_volume *v, unsigned cluster, void *dst,
                              unsigned length, int require_eoc)
{
    if (length > __INT_MAX__) {
        return ZOIB_EBADMSG;
    }
    if ((__UINTPTR_TYPE__)dst > (__UINTPTR_TYPE__)-1 - length) {
        return ZOIB_EINVAL;
    }
    if (!valid_file_chain(v, cluster, length, require_eoc)) {
        return ZOIB_EBADMSG;
    }

    unsigned scratch[SECTOR / sizeof(unsigned)];
    unsigned char *out = (unsigned char *)dst;
    unsigned left = length;

    for (;;) {
        unsigned lba = CLUSTER_LBA(cluster);

        for (unsigned s = 0; s < v->cluster_sectors; ++s) {
            if (read_sector(lba + s, scratch) < 0) {
                return ZOIB_EIO;
            }

            unsigned count = left < SECTOR ? left : (unsigned)SECTOR;
            const unsigned char *in = (const unsigned char *)scratch;

            for (unsigned i = 0; i < count; ++i) {
                *out++ = *in++;
            }

            left -= count;
            if (!left) {
                return ZOIB_OK;
            }
        }

        cluster = NEXT_CLUSTER(cluster);
    }
}

zoib_result zoib_sd_read_prefix(const struct zoib_sd_file *file, void *dst, unsigned length)
{
    if (!file || !dst || !length) {
        return ZOIB_EINVAL;
    }

    const struct fw_volume *v = mounted_volume();

    if (!v) {
        return ZOIB_ENOTREADY;
    }
    if (length > file->size) {
        return ZOIB_EBADMSG;
    }

    return read_exact(v, file->first_cluster, dst, length, 0);
}

zoib_result zoib_sd_read_package(const struct zoib_sd_file *file, void *dst, unsigned capacity)
{
    if (!file || !dst) {
        return ZOIB_EINVAL;
    }

    const struct fw_volume *v = mounted_volume();

    if (!v) {
        return ZOIB_ENOTREADY;
    }

    const unsigned size = file->size;

    if (!size || size > capacity) {
        return ZOIB_EBADMSG;
    }

    return read_exact(v, file->first_cluster, dst, size, 1);
}
#endif
