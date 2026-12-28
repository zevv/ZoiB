/* Fake resident for the package loader: build identity, platform calls
 * that count code syncs and IRQ masks, the runtime export tables (never
 * called), and the installer side of boot/interfaces.h: active packages
 * provide the interfaces in fake_resident.providers, and zoib_publish
 * records the publication. Include it once per runner. */
#ifndef TEST_FAKE_RESIDENT_H
#define TEST_FAKE_RESIDENT_H
#include <assert.h>
#include <string.h>
#include <zlib.h>
#include "../../src/firmware/boot/install.h"

const zinfo_t zoib_info = {
    .magic = ZINFO_MAGIC, .build_id = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 } };
struct zoib_runtime_exports zoib_exports;

struct zoib_publication {
    unsigned id;
};

static struct {
    unsigned syncs, masks;
    uint32_t synced[2];             /* address and size of the last sync */
    struct zoib_provider providers[2];
    unsigned nprovider;
    unsigned published;             /* id of the last publication, or 0 */
} fake_resident;

static uint32_t fake_adler(uint32_t sum, const uint8_t *p, unsigned n) { return adler32(sum, p, n); }

static void fake_sync(uint32_t address, unsigned size)
{
    ++fake_resident.syncs;
    fake_resident.synced[0] = address;
    fake_resident.synced[1] = size;
}

static uint32_t fake_irq_save(void) { return ++fake_resident.masks; }
static void fake_irq_restore(uint32_t mask) { assert(mask == fake_resident.masks); --fake_resident.masks; }

const struct zpk_platform zoib_package_platform = {
    .adler32 = fake_adler, .sync_code = fake_sync,
    .irq_save = fake_irq_save, .irq_restore = fake_irq_restore,
};

/* Built-in names first, as the installer does. */
zoib_result zoib_find_provider(const struct zpk_name *name, struct zoib_provider *out)
{
    zoib_result rc = zoib_find_builtin(name, out);
    if (rc != ZOIB_ENOENT) return rc;
    for (unsigned i = 0; i < fake_resident.nprovider; ++i) {
        if (zpk_same_name(&fake_resident.providers[i].id.name, name)) {
            *out = fake_resident.providers[i];
            return ZOIB_OK;
        }
    }
    return ZOIB_ENOENT;
}

void zoib_publish(const struct zoib_publication *publication)
{
    fake_resident.published = publication->id;
}

/* An active package that provides name at version with slots entries in table. */
static void fake_resident_provide(const char *name, unsigned version, unsigned slots, const void *table)
{
    struct zoib_provider *p = &fake_resident.providers[fake_resident.nprovider++];
    memset(p, 0, sizeof *p);
    memcpy(p->id.name.text, name, strlen(name));
    p->id.version = version;
    p->id.slots = slots;
    p->table = table;
}

/* No active package, nothing published or synced. */
static void fake_resident_reset(void)
{
    memset(&fake_resident, 0, sizeof fake_resident);
}

#endif
