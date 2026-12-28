#ifndef ZOIB_RUNTIME_FS_H
#define ZOIB_RUNTIME_FS_H
#include "zfs.h"

zoib_result zsd_fs_list(const void *, const char *, unsigned, zsd_fs_entry *, unsigned);
zoib_result zsd_fs_open(const void *, const char *, zsd_fs_mode);
zoib_result zsd_fs_read(const void *, unsigned, void *, unsigned);
zoib_result zsd_fs_write(const void *, const void *, unsigned);
zoib_result zsd_fs_close(const void *);
zoib_result zsd_fs_poll(const void *, unsigned *, int *);

/* Stock card-detect edge and outer foreground poll respectively. */
void zsd_removed(unsigned arg);
void zsd_recover(void);
zoib_result zsd_watch(void);
#endif
