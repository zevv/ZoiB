/* Stock 5.41 SD records shared by the boot reader and the queued filesystem.
 * The raw mount and the foreground service see the same volume. */
#ifndef ZOIA_SD_H
#define ZOIA_SD_H

struct fw_volume {
    unsigned short sector_bytes;
    unsigned char cluster_sectors;
    unsigned char unused03[9];
    unsigned total_sectors;   /* +0x0c, 0x125f6 */
    unsigned cluster_count;   /* +0x10, 0x12654 */
    unsigned root_cluster;    /* +0x14, 0x126a0 */
    unsigned partition_lba;   /* +0x18, 0x128c4 */
    unsigned fat_lba;         /* +0x1c, 0x126a8 */
    unsigned fat_sectors;     /* +0x20, 0x1263e */
    unsigned data_lba;        /* +0x24, 0x126aa */
    const unsigned *fat;      /* +0x28, 0x126bc */
};

struct fw_dir {
    char *name;
    unsigned lba, slot, cluster;
};
struct fw_file {
    char *name;
    unsigned lba, slot, cluster, size;
};
struct fw_entry {
    char *name;
    char short_name[11];
    unsigned char is_dir;
    unsigned cluster, size;
};

typedef void (*fw_dir_cb)(struct fw_dir *, unsigned);
typedef void (*fw_file_cb)(struct fw_file *, unsigned);
typedef void (*fw_list_cb)(struct fw_entry **, unsigned, unsigned);
typedef void (*fw_status_cb)(unsigned);

#ifndef ZOIB_HOST
ZOIB_ASSERT(sizeof(struct fw_volume) == 0x2c, sd_volume_size);
ZOIB_ASSERT(__builtin_offsetof(struct fw_volume, fat) == 0x28, sd_volume_fat);
ZOIB_ASSERT(sizeof(struct fw_dir) == 16, sd_dir_size);
ZOIB_ASSERT(sizeof(struct fw_file) == 20, sd_file_size);
ZOIB_ASSERT(sizeof(struct fw_entry) == 24, sd_entry_size);
#endif
#endif
