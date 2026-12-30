/* One foreground reader. The package owns the accepted transfer and its
 * buffer; the instance owns only the DSP state. A new owner can attach
 * while we drain a previous transfer, even at the same instance address. */
#include "zasset.h"
#include "zoia.h"
#include "zfs.h"
#include "zmod.h"
#include "zpackage.h"
#include "zsched.h"
#ifdef __bfin__
#include "bfin.hh"
#endif

const struct zoib_SCHED_v1 *asset_sched ZOIB_IMPORTS;
const struct zoib_SDFS_v2 *asset_fs ZOIB_IMPORTS;
const struct zoib_ASSET_v2 *asset_api ZOIB_IMPORTS;

enum phase { IDLE, WATCH, OPEN, WAIT_OPEN, READ, WAIT_READ, CLOSE, WAIT_CLOSE, BUILD, STOPPED };
static void advance(struct zsched_work *work);
static struct zsched_work work = { .run = advance };
static struct {
    enum phase phase;
    zinst_t *owner;
    volatile int *status;
    int valid;
    char name[ZNAME_SIZE]; /* empty for an invalid reference */
    void *buffer;
    unsigned bytes;
    zoib_result error;
    uint64_t deadline;
} job __asm__("_job");

int asset_busy(void)
{
    return job.phase != WATCH && job.phase != IDLE;
}

static void selected(zinst_t *inst)
{
    (void)inst;
    /* Allow an explicit retry of the same file, never a polling retry loop. */
    if (job.phase == WATCH && *job.status < 0) job.valid = 0;
}

int asset_special(zinst_t *inst, int index)
{
    return asset_api->special(inst, index);
}

void asset_pick(zinst_t *inst, int index, zasset_done done)
{
    asset_api->pick(inst, index, done);
}

void asset_codec(zinst_t *inst, void **buf, unsigned *size, int save)
{
    asset_api->codec(inst, buf, size, save);
}

const char *asset_label(int instance, int index, int value)
{
    /* 0x352a8 passes the edited instance in R0. */
    return asset_api->label((const zinst_t *)(uintptr_t)instance, index, value);
}

/* ZBASE keeps the reference. An invalid one gives the empty name. */
static void file_name(char *out)
{
    if (asset_api->name(job.owner, out, ZNAME_SIZE) != ZOIB_OK) *out = 0;
}

static int current(void)
{
    char name[ZNAME_SIZE];
    if (!job.owner || !job.valid) return 0;
    file_name(name);
    for (unsigned i = 0; name[i] == job.name[i]; ++i)
        if (!name[i]) return 1;
    return 0;
}

static void drop_file(void)
{
    if (job.buffer) fw_free(job.buffer);
    job.buffer = 0;
}

void asset_drop_file(void)
{
    if (job.phase == BUILD) drop_file();
}

static void finish(zoib_result result)
{
    if (asset_format.release) asset_format.release();
    drop_file();
    if (result == ZOIB_EQUARANTINED) {
        job.phase = STOPPED;
        if (job.owner) *job.status = -(int)result;
        return;
    }
    job.phase = job.owner ? WATCH : IDLE;
    if (!current()) {
        job.valid = 0;
        return;
    }
    /* Publish the complete asset to the audio IRQ last. */
#ifdef __bfin__
    bfin::barrier();
#endif
    *job.status = result == ZOIB_OK ? READY : -(int)result;
}

static void enter(enum phase next)
{
    job.phase = next;
    job.deadline = asset_sched->now() + zsched_ms(1500);
}

static void start_io(zoib_result result, enum phase pending)
{
    if (result == ZOIB_OK) {
        job.phase = pending;
        return;
    }
    if (result == ZOIB_EBUSY && asset_sched->now() < job.deadline) return;
    if (job.phase == READ && result != ZOIB_EQUARANTINED) {
        job.error = result;
        enter(CLOSE);
        return;
    }
    finish(job.phase == CLOSE ? ZOIB_EQUARANTINED : result);
}

static void poll_io(void)
{
    unsigned n;
    int done;
    zoib_result result = asset_fs->poll(&job, &n, &done);
    if (result != ZOIB_OK) {
        finish(job.phase == WAIT_OPEN ? result : ZOIB_EQUARANTINED);
        return;
    }
    if (!done) return;

    if (job.phase == WAIT_OPEN) {
        job.bytes = n;
        if (!current()) job.valid = 0;
        else if (!asset_format.accept(n)) job.error = ZOIB_EBADMSG;
        else if (!(job.buffer = fw_alloc(ZALLOC_SDRAM, n))) job.error = ZOIB_ENOMEM;
        enter(job.buffer ? READ : CLOSE);
    } else if (job.phase == WAIT_READ) {
        if (n != job.bytes) job.error = ZOIB_EIO;
        enter(CLOSE);
    } else if (job.error || !current()) {
        finish(job.error);
    } else {
        result = asset_format.begin(job.owner, job.buffer, job.bytes);
        if (result != ZOIB_OK || !asset_format.step) finish(result);
        else {
            *job.status = PREPARING;
            job.phase = BUILD;
        }
    }
}

static void advance(struct zsched_work *item)
{
    switch (job.phase) {
    case WATCH:
        /* Follow the surviving instance's options, including editor Back. */
        if (asset_api->browsing() || current()) break;
        file_name(job.name);
        job.valid = 1;
        job.error = ZOIB_OK;
        *job.status = READING;
        if (asset_format.reset) asset_format.reset(job.owner);
        if (!job.name[0]) finish(ZOIB_EOPTIONS);
        else enter(OPEN);
        break;
    case OPEN:
        if (!current()) finish(ZOIB_OK);
        else start_io(asset_fs->open(&job, job.name, ZSD_FS_READ), WAIT_OPEN);
        break;
    case READ:
        if (!current()) {
            job.valid = 0; /* Back during close cannot resurrect a skipped read. */
            enter(CLOSE);
        } else start_io(asset_fs->read(&job, 0, job.buffer, job.bytes), WAIT_READ);
        break;
    case CLOSE:
        start_io(asset_fs->close(&job), WAIT_CLOSE);
        break;
    case WAIT_OPEN:
    case WAIT_READ:
    case WAIT_CLOSE:
        poll_io();
        break;
    case BUILD: {
        if (!current()) {
            finish(ZOIB_OK);
            break;
        }
        int done = 0;
        zoib_result result = asset_format.step(job.owner, &done);
        if (result != ZOIB_OK || done) finish(result);
        break;
    }
    case IDLE:
    case STOPPED:
        return;
    }
    if (job.phase == IDLE || job.phase == STOPPED) return;
    uint64_t next = job.phase == WATCH ? asset_sched->now() + zsched_ms(40) : 0;
    if (asset_sched->arm_at(item, next) != ZOIB_OK) finish(ZOIB_EQUARANTINED);
}

zoib_result asset_attach(zinst_t *inst, volatile int *status)
{
    zoib_result bound = asset_api->bind(inst, &asset_format.type, selected);
    if (bound != ZOIB_OK) return bound;
    if (job.phase == STOPPED) return ZOIB_EQUARANTINED;
    if (job.owner) return ZOIB_EBUSY;
    if (!status) return ZOIB_EINVAL;
    if (job.phase == IDLE) {
        /* SCHED never calls back inline. A refused arm must not claim ownership. */
        zoib_result result = asset_sched->arm_at(&work, 0);
        if (result != ZOIB_OK) return result;
        job.phase = WATCH;
    }
    job.owner = inst;
    job.status = status;
    job.valid = 0;
    return ZOIB_OK;
}

void asset_detach(zinst_t *inst)
{
    if (job.owner != inst) return;
    job.owner = 0;
    job.status = 0;
    job.valid = 0;
    if (job.phase == WATCH || job.phase == OPEN || job.phase == BUILD) {
        (void)asset_sched->cancel(&work);
        finish(ZOIB_OK);
    }
    /* Otherwise an open or in-flight file still needs polling and close. */
}
