/* MONITOR service: runtime status, inventory and direct package delivery. */
#include "monitor.h"
#include "zoia.h"
#include "zpackage.h"
#include "zinstall.h"
#include "zsched.h"
#include "zsd_busy.h"
#include "ztransfer.h"
#include "wire/zbytes.h"

ZOIB_ASSERT(1 + ZMON_ACTIVE_BYTES == ZMON_DELIVERY_BYTES, monitor_delivery_size);
ZOIB_ASSERT(ZOIB_INSTALL_LOADED == ZMON_LOADED, monitor_loaded);
ZOIB_ASSERT(ZOIB_INSTALL_REPLACED == ZMON_REPLACED, monitor_replaced);
ZOIB_ASSERT(ZOIB_INSTALL_UNCHANGED == ZMON_UNCHANGED, monitor_unchanged);

extern const zinfo_t zoib_info;
struct {
    const struct zoib_INSTALL_v4 *install;
    const struct zoib_SCHED_v1 *sched;
} zmon ZOIB_IMPORTS;

/* Only a new boot clears this result after an accepted request. */
static zoib_result reset_result;

/* The router still needs to enqueue its ACK. At MIDI line rate even a
 * full 128-byte FIFO drains in 41 ms. Never reset during card activity. */
static void reboot(struct zsched_work *work)
{
    (void)work;
    if (!zsd_busy() && !fw_fs_dirty) {
        bfrom_SysControl(6, 0, 0); /* BF51x SYSRESET | CORERESET */
        reset_result = ZOIB_EIO; /* A successful ROM call never returns. */
    }
}

static struct zsched_work reset_work = { .run = reboot };

int zmon_reset_pending(void)
{
    return reset_work.link != 0;
}

/* The package loader zero-fills transfer state. MONITOR owns one encoded
 * chunk; INSTALL owns file geometry, the CRC and the next file offset. */
static unsigned zmon_buffered;
static uint8_t zmon_continuation;
static uint8_t zmon_encoded[ZTRANSFER_CHUNK];
static uint8_t zmon_decoded[ZTRANSFER_CHUNK];

static void zmon_encode_active(uint8_t *out, const struct zoib_active *a)
{
    memcpy(out, &a->name, ZPK_NAME_SIZE);
    memcpy(out + ZPK_NAME_SIZE, &a->kind, ZPK_KIND_SIZE);
    zput_le(out + 16, a->base, 4);
    zput_le(out + 20, a->size, 4);
    zput_le(out + 24, a->checksum, 4);
    zput_le(out + 28, a->crc, 4);
}

static zoib_result zmon_status(uint8_t *payload, unsigned *reply_length)
{
    struct zoib_runtime_info info;
    zoib_result rv = zmon.install->runtime_info(&info);
    if (rv != ZOIB_OK) {
        return rv;
    }

    memcpy(payload, zoib_info.version, 4);
    memcpy(payload + 4, zoib_info.build_id, 16);
    memcpy(payload + 20, zoib_info.base_sha256, 32);
    zput_le(payload + 52, info.checksum, 4);
    zput_le(payload + 56, info.arena_start, 4);
    zput_le(payload + 60, info.arena_end, 4);
    zput_le(payload + 64, zmon_counts.frames, 4);
    zput_le(payload + 68, zmon_counts.errors, 4);
    zput_le(payload + 72, zmon_counts.drops, 4);
    *reply_length = ZMON_STATUS_BYTES;
    return ZOIB_OK;
}

/* The installer owns name validation and exact matching. Consume the
 * request argument before writing any records to the same buffer. */
static zoib_result zmon_inventory(uint8_t *payload, int by_name,
                                  unsigned *reply_length)
{
    const uint8_t *arg = payload + 2;
    uint32_t index = by_name ? 0 : zget_le(arg, 4);
    unsigned used = 0;

    while (used + ZMON_ACTIVE_BYTES <= ZL_MAX_PAYLOAD) {
        struct zoib_active a;
        zoib_result rv = by_name ? zmon.install->find(zpk_name_at(arg), &a)
                                 : zmon.install->active(index, &a);
        if (rv == ZOIB_ENOENT) {
            break;
        }
        if (rv != ZOIB_OK) {
            return rv;
        }

        zmon_encode_active(payload + used, &a);
        used += ZMON_ACTIVE_BYTES;
        if (by_name || index == (uint32_t)~0u) {
            break;
        }
        ++index;
    }
    *reply_length = used;
    return ZOIB_OK;
}

static zoib_result zmon_data(const uint8_t *arg, unsigned length)
{
    if (length <= 2 || length - 2 > ZTRANSFER_FRAGMENT) {
        return ZOIB_EINVAL;
    }
    unsigned offset = zget_le(arg, 2);
    if (offset && offset != zmon_buffered) {
        return ZOIB_ESTALE;
    }
    unsigned bytes = length - 2;
    if (bytes > ZTRANSFER_CHUNK - offset) {
        return ZOIB_EINVAL;
    }
    memcpy(zmon_encoded + offset, arg + 2, bytes);
    zmon_buffered = offset + bytes;
    return ZOIB_OK;
}

static zoib_result zmon_chunk(uint8_t *payload, unsigned length,
                              unsigned *reply_length)
{
    unsigned encoded = zmon_buffered;
    zmon_buffered = 0; /* Every recognized CHUNK consumes the buffered data. */
    if (length != 10) {
        return ZOIB_EINVAL;
    }
    const uint8_t *arg = payload + 2;
    unsigned raw = zget_le(arg + 4, 2);
    if (!raw || raw > ZTRANSFER_CHUNK || encoded > raw) {
        return ZOIB_EINVAL;
    }
    uint32_t offset = zget_le(arg, 4);
    if (!encoded || (offset && !zmon_continuation)) {
        return ZOIB_ESTALE;
    }

    const uint8_t *chunk = zmon_encoded;
    if (encoded < raw) {
        zoib_result decoded = ztransfer_inflate_chunk(zmon_encoded, encoded, zmon_decoded, raw);
        if (decoded != ZOIB_OK) {
            return decoded;
        }
        chunk = zmon_decoded;
    }

    struct zoib_delivery delivery;
    zoib_result rv = zmon.install->write(offset, chunk, raw, zget_le(arg + 6, 4), &delivery);
    if (rv != ZOIB_OK) {
        return rv;
    }
    zmon_continuation = delivery.action == ZOIB_INSTALL_MORE;
    if (zmon_continuation) {
        *reply_length = 0;
    } else {
        payload[0] = (uint8_t)delivery.action;
        zmon_encode_active(payload + 1, &delivery.active);
        *reply_length = ZMON_DELIVERY_BYTES;
    }
    return ZOIB_OK;
}

zoib_result zmon_command(uint8_t *payload, unsigned length, unsigned *reply_length)
{
    if (!length) {
        return ZOIB_EINVAL;
    }
    if (payload[0] != ZMON_PROTO) {
        return ZOIB_EVERSION;
    }
    if (length < 2) {
        return ZOIB_EINVAL;
    }

    unsigned op = payload[1];
    unsigned args = length - 2;
    switch (op) {
    case ZMON_PING:
        for (unsigned i = 0; i < args; ++i) {
            payload[i] = payload[i + 2];
        }
        *reply_length = args;
        return ZOIB_OK;
    case ZMON_RESET_STATE:
        *reply_length = 0;
        return args ? ZOIB_EINVAL : reset_result;
    case ZMON_RESET: {
        if (args != 4 || zget_le(payload + 2, 4) != ZMON_RESET_KEY) {
            return ZOIB_EINVAL;
        }
        if (zsd_busy() || fw_fs_dirty) {
            return ZOIB_EBUSY;
        }
        *reply_length = 0;
        zoib_result rc = zmon.sched->arm_at(&reset_work, zmon.sched->now() + zsched_ms(75));
        if (rc == ZOIB_OK) reset_result = ZOIB_EBUSY;
        return rc;
    }
    case ZMON_STATUS:
        if (args) {
            return ZOIB_EINVAL;
        }
        return zmon_status(payload, reply_length);
    case ZMON_ACTIVE:
    case ZMON_FIND: {
        int by_name = op == ZMON_FIND;
        if (args != (by_name ? 8u : 4u)) {
            return ZOIB_EINVAL;
        }
        return zmon_inventory(payload, by_name, reply_length);
    }
    case ZMON_DATA:
    case ZMON_CHUNK: {
        zoib_result rv = op == ZMON_DATA ? zmon_data(payload + 2, args)
                                        : zmon_chunk(payload, args, reply_length);
        if (rv != ZOIB_OK) {
            zmon_buffered = 0;
            zmon_continuation = 0;
        } else if (op == ZMON_DATA) {
            *reply_length = 0;
        }
        return rv;
    }
    default:
        return ZOIB_ENOTSUP;
    }
}
