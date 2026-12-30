/* ZPK runtime ABI 3. Package-side declarations, independent of the loader. */
#ifndef ZOIB_ZPACKAGE_H
#define ZOIB_ZPACKAGE_H

#include "zint.h"
#include "zoib_result.h"
#include "wire/metrics.h"

/* Build-only distribution policy. GOOD ships on SD, BAD and UGLY in extras.
 * Each package emits one non-loaded record. Zero is deliberately invalid. */
enum class Quality : unsigned { Good = 1, Bad = 2, Ugly = 3 };
#ifdef ZOIB_HOST
#define ZOIB_QUALITY(grade)
#else
#define ZOIB_QUALITY(grade) \
    static const uint32_t zoib_package_quality __attribute__((section(".zquality"), used)) = (uint32_t)(grade)
#endif

/* Optional. Define zoib_exports as a typed table or a struct of tables. */
#define ZOIB_EXPORTS __attribute__((section(".data.zoib_exports")))

/* Define an externally linked typed pointer or a struct of typed pointers,
 * without an initializer. The loader binds these fields before zoib_init;
 * the package reads them directly throughout its lifetime. */
#define ZOIB_IMPORTS __attribute__((section(".zoib_imports"), used))

/* MONITOR reads metrics on demand in the main loop. Names are zero-padded
 * C identifiers. */
#define ZMETRIC_NAME_SIZE 8
#define ZMETRIC_SIZE      16

enum class MetricForm : uint8_t { Variable = 1, Function = 2 };

struct zinst;
struct zmetric {
    char name[ZMETRIC_NAME_SIZE] __attribute__((nonstring));
    uint8_t format;             /* ZMET_VERSION | type << 4 */
    uint8_t scope;              /* ZMET_PACKAGE or ZMET_INSTANCE */
    uint8_t form;               /* MetricForm */
    uint8_t spare;              /* zero */
    union {
        const volatile uint32_t *variable;  /* package or stock address */
        uint32_t (*function)(void);
        uint32_t offset;                    /* bytes from inst->state */
        uint32_t (*instance)(struct zinst *);
    } at;
};
#ifndef ZOIB_HOST
ZOIB_ASSERT(sizeof(struct zmetric) == ZMETRIC_SIZE && __alignof__(struct zmetric) == 4, zmetric_layout);
#endif

/* Native __start/__stop symbols need a C identifier. The pedal linker
 * sorts numeric suffixes to preserve declaration order within each file. */
#define ZMETRIC_STR_(x) #x
#define ZMETRIC_STR(x) ZMETRIC_STR_(x)
#ifdef ZOIB_HOST
#define ZMETRIC_SECTION "zmetrics"
#else
#define ZMETRIC_SECTION ".zmetrics." ZMETRIC_STR(__COUNTER__)
#endif

/* Eight-byte names need no terminator. Short names retain their zero padding. */
template<bool valid, unsigned N>
consteval zmetric metric_record(const char (&name)[N], zmetric record)
{
    static_assert(valid, "invalid metric type or alignment");
    static_assert(N - 1 <= ZMETRIC_NAME_SIZE, "metric name too long");
    for (unsigned i = 0; i < N - 1; ++i) record.name[i] = name[i];
    return record;
}
#define ZMETRIC_ITEM(id, scope_, form_, field, value, ok) \
    metric_record<(ok)>(#id, { .name = {}, .format = ZMET_VERSION | ZMET_UINT32 << 4, \
        .scope = (scope_), .form = (uint8_t)(form_), .spare = 0, .at = { .field = (value) } })

#define ZMETRIC_RECORD(id, form_, field, value, ok) \
    static const struct zmetric zmetric_rec_##id \
        __attribute__((section(ZMETRIC_SECTION), used, aligned(4))) = \
        ZMETRIC_ITEM(id, ZMET_PACKAGE, form_, field, value, ok)

/* Package metrics. Instance metrics belong to a module spec (zmod.h). */
#define ZMETRIC_VAR(id, var) \
    ZMETRIC_RECORD(id, MetricForm::Variable, variable, &(var), \
                   __is_same(decltype(var), uint32_t) || __is_same(decltype(var), volatile uint32_t))

#define ZMETRIC_FN(id, fn) \
    ZMETRIC_RECORD(id, MetricForm::Function, function, fn, \
                   __is_same(decltype(fn), uint32_t (void)))

/* Optional. previous is the prior image's DATA for replacement, otherwise
 * nullptr. Reject unsupported replacement. A failing init must publish nothing.
 * A hook guard can still fail after init: hook owners prepare private state
 * only. Hookless consumers may register as their last fallible operation. */
typedef zoib_result zoib_initializer(const void *previous);
extern "C" zoib_initializer zoib_init;

/* A hooked package may defer one final, bounded registration from init.
 * Called after the last guard, with IRQs masked. Failure must have no
 * effects; success guarantees publication. No blocking, reentry or changes
 * to hook sites or records. */
using zoib_registration = zoib_result ();
struct zoib_COMMIT_v1 {
    zoib_result (*defer)(zoib_registration *);
};

/* Optional. Invoked after successful replacement to retire package-owned
 * work, not live instances. Must not fail or initiate another install. */
typedef void zoib_retirement(void);
extern "C" zoib_retirement zoib_retire;

#endif
