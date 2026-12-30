/* SD service: dispatch versioned requests and advance stock I/O on STATUS. */

#include "service.h"
#include "wire/zbytes.h"
#include "zpackage.h"
#include "zfs.h"

ZOIB_QUALITY(Quality::Bad);

const struct zoib_MIDI_v2 *zsd_midi ZOIB_IMPORTS;
const struct zoib_SDFS_v2 *zsd_fs ZOIB_IMPORTS;

ZOIB_ASSERT(2 + 6 + ZSD_FRAGMENT <= ZL_MAX_PAYLOAD, zsd_data_request_fit);
ZOIB_ASSERT(ZSD_LIST_HEADER + 5 + ZNAME_SIZE - 1 <= ZL_MAX_PAYLOAD, zsd_list_record_fit);
ZOIB_ASSERT(ZSD_PAGE < 256, zsd_list_count_fit);

enum class SdPhase {
    Idle,
    /* Only these phases, through Decoding, accept STATUS. */
    OpeningR,
    OpeningWrite,
    Removing,
    Listing,
    Closing,
    Reading,
    Writing,
    Decoding,
    Fetching,
    Uploading,
    Dead
};

/* Package BSS. Keep the active I/O buffer alive until the backend finishes;
 * stock DMA still uses the filesystem backend's own sector storage. */
static uint8_t encoded_chunk[ZSD_CHUNK];
static uint8_t raw_chunk[ZSD_CHUNK];

static struct state {
    SdPhase phase;
    unsigned serial;      /* most recently issued job/transfer ticket */
    unsigned fd;          /* ticket from the successful open */
    unsigned position;
    unsigned size;

    unsigned sum;         /* checksum of the uncompressed chunk */
    unsigned length;      /* uncompressed bytes in this chunk */
    unsigned encoded;     /* bytes expected on upload */
    unsigned used;        /* bytes transferred so far */

    uint8_t writable;
    uint8_t write_failed;

    char name[ZNAME_SIZE];
    zsd_fs_entry entries[ZSD_PAGE];
} s = {};

static void copy(uint8_t *d, const uint8_t *p, unsigned n)
{
    while (n--) {
        *d++ = *p++;
    }
}

/* Asynchronous replies own a single discriminator byte. */
static zoib_result done(uint8_t *p, const uint8_t *end, unsigned *reply_length)
{
    p[0] = ZSD_DONE;
    *reply_length = end - p;
    return ZOIB_OK;
}

static zoib_result pending(uint8_t *p, unsigned *reply_length)
{
    p[0] = ZSD_PENDING;
    zput_le(p + 1, s.serial, 4);
    *reply_length = 5;
    return ZOIB_OK;
}

static zoib_result read_info(uint8_t *p, unsigned ticket, unsigned n, unsigned sum,
                             unsigned *reply_length)
{
    return done(p, zput_le(zput_le(zput_le(p + 1, ticket, 4), n, 2), sum, 4), reply_length);
}

/* SDFS returns only valid names. Records that do not fit go to the next
 * page; the first record always fits. */
static zoib_result list_info(uint8_t *p, unsigned count, unsigned *reply_length)
{
    uint8_t *out = p + ZSD_LIST_HEADER;
    unsigned sent = 0;

    if (count > ZSD_PAGE) {
        return ZOIB_EIO;
    }

    for (; sent < count; ++sent) {
        const char *name = s.entries[sent].name;
        unsigned n = zname_length(name);

        if (!zname_ok(name, n)) {
            return ZOIB_EIO;
        }
        if (out + 5 + n > p + ZL_MAX_PAYLOAD) {
            break;
        }

        out = zput_le(out, s.entries[sent].size, 4);
        *out++ = n;
        copy(out, (const uint8_t *)name, n);
        out += n;
    }

    p[1] = sent;
    p[2] = sent == count && count < ZSD_PAGE;
    return done(p, out, reply_length);
}

/* Successful starts accept work, but only a subsequent STATUS may poll it. */
static zoib_result start(uint8_t *p, unsigned *reply_length, SdPhase phase, zoib_result rv)
{
    if (rv == ZOIB_EQUARANTINED) {
        s.phase = SdPhase::Dead;
    }
    if (rv != ZOIB_OK) {
        return rv;
    }

    if (phase != SdPhase::Writing) { /* COMMIT keeps its WRITE_BEGIN ticket. */
        ++s.serial;
    }
    s.phase = phase;
    return pending(p, reply_length);
}

static zoib_result decode(void)
{
    if (s.encoded == s.length) {
        return ztransfer_adler(1, encoded_chunk, s.length) == s.sum ? ZOIB_OK : ZOIB_EINTEGRITY;
    }

    return ztransfer_decode(encoded_chunk, s.encoded, raw_chunk, s.length, s.sum);
}

static zoib_result poll(uint8_t *p, unsigned *reply_length)
{
    SdPhase phase = s.phase;

    if (phase == SdPhase::Decoding) {
        zoib_result rv = decode();

        s.phase = SdPhase::Idle;
        if (rv != ZOIB_OK) {
            return rv;
        }

        const uint8_t *chunk = s.encoded == s.length ? encoded_chunk : raw_chunk;
        return start(p, reply_length, SdPhase::Writing, zsd_fs->write(&s, chunk, s.length));
    }

    unsigned value;
    int finished;
    zoib_result rv = zsd_fs->poll(&s, &value, &finished);
    if (rv != ZOIB_OK) {
        s.phase = phase == SdPhase::Closing || rv == ZOIB_EQUARANTINED ? SdPhase::Dead : SdPhase::Idle;
        if (phase == SdPhase::Writing) {
            s.write_failed = 1; /* some sectors may already have reached the card */
        }
        return rv;
    }
    if (!finished) {
        return pending(p, reply_length);
    }

    s.phase = SdPhase::Idle;
    switch (phase) {
    case SdPhase::OpeningR:
    case SdPhase::OpeningWrite:
        if (value > ZFILE_MAX_SIZE || (phase == SdPhase::OpeningWrite && value)) {
            s.phase = SdPhase::Dead;
            return ZOIB_EIO;
        }

        s.fd = s.serial;
        s.size = value;
        s.position = 0;
        s.writable = phase == SdPhase::OpeningWrite;
        s.write_failed = 0;
        return done(p, zput_le(zput_le(p + 1, s.fd, 4), value, 4), reply_length);
    case SdPhase::Listing:
        return list_info(p, value, reply_length);
    case SdPhase::Closing:
        s.fd = 0;
        return done(p, p + 1, reply_length);
    case SdPhase::Removing:
        return done(p, p + 1, reply_length);
    case SdPhase::Reading:
        if (value != s.length) {
            return ZOIB_EIO;
        }

        s.phase = SdPhase::Fetching;
        s.used = 0;
        s.position += value;
        return read_info(p, s.serial, value, ztransfer_adler(1, raw_chunk, value), reply_length);
    case SdPhase::Writing:
        if (value != s.length) {
            s.write_failed = 1;
            return ZOIB_EIO;
        }

        s.position += value;
        return done(p, zput_le(p + 1, value, 2), reply_length);
    default:
        return ZOIB_ESTALE;
    }
}

static zoib_result transfer(uint8_t *p, SdOp op, const uint8_t *a, unsigned len,
                            unsigned *reply_length)
{
    unsigned id = zget_le(a, 4);
    if (s.phase != (op == SdOp::Fetch ? SdPhase::Fetching : SdPhase::Uploading) || !id || id != s.serial) {
        return ZOIB_ETICKET;
    }

    if (op == SdOp::Commit) {
        if (s.used != s.encoded) {
            return ZOIB_EINVAL;
        }

        s.phase = SdPhase::Decoding;
        return pending(p, reply_length);
    }

    if (zget_le(a + 4, 2) != s.used) {
        return ZOIB_EINVAL;
    }

    if (op == SdOp::Data) {
        unsigned count = len - 6;

        if (count > s.encoded - s.used) {
            return ZOIB_EINVAL;
        }

        copy(encoded_chunk + s.used, a + 6, count);
        s.used += count;
        *reply_length = 0;
        return ZOIB_OK;
    }

    unsigned count = s.length - s.used;
    if (count > ZSD_FRAGMENT) {
        count = ZSD_FRAGMENT;
    }

    copy(p, raw_chunk + s.used, count);
    s.used += count;
    if (s.used == s.length) {
        s.phase = SdPhase::Idle;
    }

    *reply_length = count;
    return ZOIB_OK;
}

static zoib_result sd_command(uint8_t *p, unsigned length, unsigned *reply_length)
{
    if (!length || length > ZL_MAX_PAYLOAD) {
        return ZOIB_EINVAL;
    }
    if (p[0] != ZSD_PROTO) {
        return ZOIB_EVERSION;
    }
    if (length < 2) {
        return ZOIB_EINVAL;
    }

    const uint8_t *a = p + 2;
    unsigned len = length - 2;
    auto op = (SdOp)p[1];

    /* Validate complete argument lengths before looking at state or bytes. */
    switch (op) {
    case SdOp::OpenR:
    case SdOp::OpenX:
    case SdOp::OpenW:
    case SdOp::Remove:
        if (!len || len >= ZNAME_SIZE) {
            return ZOIB_EINVAL;
        }
        break;
    case SdOp::List:
        if (len != 2) {
            return ZOIB_EINVAL;
        }
        break;
    case SdOp::Close:
    case SdOp::Commit:
    case SdOp::Status:
        if (len != 4) {
            return ZOIB_EINVAL;
        }
        break;
    case SdOp::Seek:
        if (len != 8) {
            return ZOIB_EINVAL;
        }
        break;
    case SdOp::Read:
        if (len != 10) {
            return ZOIB_EINVAL;
        }
        break;
    case SdOp::Fetch:
        if (len != 6) {
            return ZOIB_EINVAL;
        }
        break;
    case SdOp::WriteBegin:
        if (len != 16) {
            return ZOIB_EINVAL;
        }
        break;
    case SdOp::Data:
        if (len <= 6 || len > 6 + ZSD_FRAGMENT) {
            return ZOIB_EINVAL;
        }
        break;
    default:
        return ZOIB_ENOTSUP;
    }

    if (s.phase == SdPhase::Dead) {
        return ZOIB_EQUARANTINED;
    }

    if (op == SdOp::Status) {
        unsigned id = zget_le(a, 4);
        if (!id || id != s.serial || s.phase < SdPhase::OpeningR || s.phase > SdPhase::Decoding) {
            return ZOIB_ETICKET;
        }

        return poll(p, reply_length);
    }

    if (op == SdOp::Fetch || op == SdOp::Data || op == SdOp::Commit) {
        return transfer(p, op, a, len, reply_length);
    }

    int close_staged = op == SdOp::Close && (s.phase == SdPhase::Fetching ||
                                              s.phase == SdPhase::Uploading ||
                                              s.phase == SdPhase::Decoding);
    if (s.phase != SdPhase::Idle && !close_staged) {
        return ZOIB_EBUSY;
    }

    int named = op == SdOp::OpenR || op == SdOp::OpenX || op == SdOp::OpenW || op == SdOp::Remove;
    if (op == SdOp::List || named) {
        if (s.fd) {
            return ZOIB_EBUSY;
        }
    } else if (!s.fd || zget_le(a, 4) != s.fd) {
        return ZOIB_ETICKET;
    }

    unsigned offset = len >= 8 ? zget_le(a + 4, 4) : 0;
    if (op == SdOp::Seek) {
        if (s.writable || offset > s.size) {
            return ZOIB_EINVAL;
        }

        s.position = offset;
        *reply_length = 0;
        return ZOIB_OK;
    }

    if (s.serial == 0xffffffffu) {
        return ZOIB_ELIMIT; /* no ticket reuse during this boot */
    }

    switch (op) {
    case SdOp::OpenR:
    case SdOp::OpenX:
    case SdOp::OpenW:
    case SdOp::Remove: {
        copy((uint8_t *)s.name, a, len);
        s.name[len] = 0;
        if (!zname_ok(s.name, len)) {
            return ZOIB_EINVAL;
        }

        return start(p, reply_length,
                     op == SdOp::OpenR ? SdPhase::OpeningR :
                     op == SdOp::Remove ? SdPhase::Removing : SdPhase::OpeningWrite,
                     zsd_fs->open(&s, s.name, op == SdOp::OpenR   ? ZSD_FS_READ
                                              : op == SdOp::OpenX ? ZSD_FS_CREATE
                                              : op == SdOp::OpenW ? ZSD_FS_TRUNCATE
                                                                 : ZSD_FS_REMOVE));
    }
    case SdOp::List:
        return start(p, reply_length, SdPhase::Listing, zsd_fs->list(&s, 0, zget_le(a, 2), s.entries, ZSD_PAGE));
    case SdOp::Close:
        return start(p, reply_length, SdPhase::Closing, zsd_fs->close(&s));
    case SdOp::Read: {
        unsigned count = zget_le(a + 8, 2);

        if (s.writable || offset != s.position || !count || count > ZSD_CHUNK) {
            return ZOIB_EINVAL;
        }

        unsigned remain = s.size - s.position;
        if (count > remain) {
            count = remain;
        }
        if (!count) {
            return read_info(p, 0, 0, 1, reply_length);
        }

        s.length = count;
        return start(p, reply_length, SdPhase::Reading, zsd_fs->read(&s, s.position, raw_chunk, count));
    }
    case SdOp::WriteBegin: {
        unsigned raw = zget_le(a + 8, 2);
        unsigned encoded = zget_le(a + 10, 2);

        if (!s.writable || offset != s.position || !encoded || encoded > raw || raw > ZSD_CHUNK) {
            return ZOIB_EINVAL;
        }
        if (s.write_failed) {
            return ZOIB_ESTALE;
        }
        if (raw > ZFILE_MAX_SIZE - s.position) {
            return ZOIB_ELIMIT;
        }

        s.length = raw;
        s.encoded = encoded;
        s.sum = zget_le(a + 12, 4);
        s.used = 0;
        s.phase = SdPhase::Uploading;
        zput_le(p, ++s.serial, 4);
        *reply_length = 4;
        return ZOIB_OK;
    }
    default:
        return ZOIB_ENOTSUP;
    }
}

zoib_result zoib_init(const void *previous)
{
    if (previous) {
        return ZOIB_ENOTSUP;
    }

    return zsd_midi->subscribe(ZSD_SERVICE, sd_command);
}
