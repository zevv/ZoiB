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

enum class AssetPhase { Idle, Watch, Open, WaitOpen, Read, WaitRead, Close, WaitClose, Build, Stopped };
static void advance(struct zsched_work *work);
static struct zsched_work work = { .run = advance };
static struct {
    AssetPhase phase;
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
    return job.phase != AssetPhase::Watch && job.phase != AssetPhase::Idle;
}

static void selected(zinst_t *inst)
{
    (void)inst;
    /* Allow an explicit retry of the same file, never a polling retry loop. */
    if (job.phase == AssetPhase::Watch && *job.status < 0) job.valid = 0;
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
    if (job.phase == AssetPhase::Build) drop_file();
}

static void finish(zoib_result result)
{
    if (asset_format.release) asset_format.release();
    drop_file();
    if (result == ZOIB_EQUARANTINED) {
        job.phase = AssetPhase::Stopped;
        if (job.owner) *job.status = -(int)result;
        return;
    }
    job.phase = job.owner ? AssetPhase::Watch : AssetPhase::Idle;
    if (!current()) {
        job.valid = 0;
        return;
    }
    /* Publish the complete asset to the audio IRQ last. */
#ifdef __bfin__
    bfin::barrier();
#endif
    *job.status = result == ZOIB_OK ? (int)AssetStatus::Ready : -(int)result;
}

static void enter(AssetPhase next)
{
    job.phase = next;
    job.deadline = asset_sched->now() + zsched_ms(1500);
}

static void start_io(zoib_result result, AssetPhase pending)
{
    if (result == ZOIB_OK) {
        job.phase = pending;
        return;
    }
    if (result == ZOIB_EBUSY && asset_sched->now() < job.deadline) return;
    if (job.phase == AssetPhase::Read && result != ZOIB_EQUARANTINED) {
        job.error = result;
        enter(AssetPhase::Close);
        return;
    }
    finish(job.phase == AssetPhase::Close ? ZOIB_EQUARANTINED : result);
}

static void poll_io(void)
{
    unsigned n;
    int done;
    zoib_result result = asset_fs->poll(&job, &n, &done);
    if (result != ZOIB_OK) {
        finish(job.phase == AssetPhase::WaitOpen ? result : ZOIB_EQUARANTINED);
        return;
    }
    if (!done) return;

    if (job.phase == AssetPhase::WaitOpen) {
        job.bytes = n;
        if (!current()) job.valid = 0;
        else if (!asset_format.accept(n)) job.error = ZOIB_EBADMSG;
        else if (!(job.buffer = fw_alloc(ZALLOC_SDRAM, n))) job.error = ZOIB_ENOMEM;
        enter(job.buffer ? AssetPhase::Read : AssetPhase::Close);
    } else if (job.phase == AssetPhase::WaitRead) {
        if (n != job.bytes) job.error = ZOIB_EIO;
        enter(AssetPhase::Close);
    } else if (job.error || !current()) {
        finish(job.error);
    } else {
        result = asset_format.begin(job.owner, job.buffer, job.bytes);
        if (result != ZOIB_OK || !asset_format.step) finish(result);
        else {
            *job.status = (int)AssetStatus::Preparing;
            job.phase = AssetPhase::Build;
        }
    }
}

static void advance(struct zsched_work *item)
{
    switch (job.phase) {
    case AssetPhase::Watch:
        /* Follow the surviving instance's options, including editor Back. */
        if (asset_api->browsing() || current()) break;
        file_name(job.name);
        job.valid = 1;
        job.error = ZOIB_OK;
        *job.status = (int)AssetStatus::Reading;
        if (asset_format.reset) asset_format.reset(job.owner);
        if (!job.name[0]) finish(ZOIB_EOPTIONS);
        else enter(AssetPhase::Open);
        break;
    case AssetPhase::Open:
        if (!current()) finish(ZOIB_OK);
        else start_io(asset_fs->open(&job, job.name, ZSD_FS_READ), AssetPhase::WaitOpen);
        break;
    case AssetPhase::Read:
        if (!current()) {
            job.valid = 0; /* Back during close cannot resurrect a skipped read. */
            enter(AssetPhase::Close);
        } else start_io(asset_fs->read(&job, 0, job.buffer, job.bytes), AssetPhase::WaitRead);
        break;
    case AssetPhase::Close:
        start_io(asset_fs->close(&job), AssetPhase::WaitClose);
        break;
    case AssetPhase::WaitOpen:
    case AssetPhase::WaitRead:
    case AssetPhase::WaitClose:
        poll_io();
        break;
    case AssetPhase::Build: {
        if (!current()) {
            finish(ZOIB_OK);
            break;
        }
        int done = 0;
        zoib_result result = asset_format.step(job.owner, &done);
        if (result != ZOIB_OK || done) finish(result);
        break;
    }
    case AssetPhase::Idle:
    case AssetPhase::Stopped:
        return;
    }
    if (job.phase == AssetPhase::Idle || job.phase == AssetPhase::Stopped) return;
    uint64_t next = job.phase == AssetPhase::Watch ? asset_sched->now() + zsched_ms(40) : 0;
    if (asset_sched->arm_at(item, next) != ZOIB_OK) finish(ZOIB_EQUARANTINED);
}

zoib_result asset_attach(zinst_t *inst, volatile int *status)
{
    zoib_result bound = asset_api->bind(inst, &asset_format.type, selected);
    if (bound != ZOIB_OK) return bound;
    if (job.phase == AssetPhase::Stopped) return ZOIB_EQUARANTINED;
    if (job.owner) return ZOIB_EBUSY;
    if (!status) return ZOIB_EINVAL;
    if (job.phase == AssetPhase::Idle) {
        /* SCHED never calls back inline. A refused arm must not claim ownership. */
        zoib_result result = asset_sched->arm_at(&work, 0);
        if (result != ZOIB_OK) return result;
        job.phase = AssetPhase::Watch;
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
    if (job.phase == AssetPhase::Watch || job.phase == AssetPhase::Open || job.phase == AssetPhase::Build) {
        (void)asset_sched->cancel(&work);
        finish(ZOIB_OK);
    }
    /* Otherwise an open or in-flight file still needs polling and close. */
}
