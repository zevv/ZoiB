/*
 * zinfo: the build record in our code (base pin). The compiler
 * fills the magic and the version; build/mkimage.py fills the sha256 of
 * the base image and the build id.
 */

#include "zoia.h"

extern const zinfo_t zoib_info __attribute__((section(".zinfo"), used, aligned(4))) = {
    .magic = ZINFO_MAGIC,
    .version = ZOIB_VERSION,
};
