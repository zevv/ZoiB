/* ZPK runtime ABI 3. Package-side declarations, independent of the loader. */
#ifndef ZOIB_ZPACKAGE_H
#define ZOIB_ZPACKAGE_H

#include "zint.h"
#include "zoib_result.h"

/* Build-only distribution policy. GOOD ships on SD, BAD and UGLY in extras.
 * Each package emits one non-loaded record. Zero is deliberately invalid. */
enum zoib_quality { ZOIB_GOOD = 1, ZOIB_BAD = 2, ZOIB_UGLY = 3 };
#ifdef ZOIB_HOST
#define ZOIB_QUALITY(grade)
#else
#define ZOIB_QUALITY(grade) \
    static const uint32_t zoib_package_quality __attribute__((section(".zquality"), used)) = (grade)
#endif

/* Optional. Define zoib_exports as a typed table or a struct of tables. */
#define ZOIB_EXPORTS __attribute__((section(".data.zoib_exports")))

/* Define an externally linked typed pointer or a struct of typed pointers,
 * without an initializer. The loader binds these fields before zoib_init;
 * the package reads them directly throughout its lifetime. */
#define ZOIB_IMPORTS __attribute__((section(".zoib_imports"), used))

/* Optional. previous is the prior image's DATA for replacement, otherwise
 * NULL. Reject unsupported replacement. A failing init must publish nothing.
 * A hook guard can still fail after init: hook owners prepare private state
 * only. Hookless consumers may register as their last fallible operation. */
typedef zoib_result zoib_initializer(const void *previous);
extern zoib_initializer zoib_init;

/* Optional. Invoked after successful replacement to retire package-owned
 * work, not live instances. Must not fail or initiate another install. */
typedef void zoib_retirement(void);
extern zoib_retirement zoib_retire;

#endif
