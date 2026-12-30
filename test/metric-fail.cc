/* Only CASE 0 should compile. */
#include "zmod.h"

struct state {
    uint32_t good;
    int32_t level;
    uint16_t low, high;
};
struct __attribute__((packed)) odd {
    uint16_t low;
    uint32_t level;
};
// An unused fixture must not be the reason a negative case fails.
[[maybe_unused]] static uint32_t good;
[[maybe_unused]] static int32_t level;
[[maybe_unused]] static uint64_t wide;
[[maybe_unused]] static uint32_t fn(void) { return 0; }
[[maybe_unused]] static int32_t sfn(void) { return 0; }
[[maybe_unused]] static uint32_t takes(int x) { return (uint32_t)x; }
[[maybe_unused]] static uint32_t inst(zinst_t *i) { (void)i; return 0; }

#if CASE == 0
ZMETRIC_VAR(good, good);
ZMETRIC_FN(fn, fn);
ZMOD_METRIC_TABLE(metrics, ZMOD_METRIC_VAR(abcdefgh, struct state, good), ZMOD_METRIC_FN(inst, inst));
#elif CASE == 1
ZMETRIC_VAR(ninechars, good);
#elif CASE == 2
ZMETRIC_VAR(level, level);
#elif CASE == 3
ZMETRIC_VAR(wide, wide);
#elif CASE == 4
ZMETRIC_FN(sfn, sfn);
#elif CASE == 5
ZMETRIC_FN(takes, takes);
#elif CASE == 6
ZMOD_METRIC_TABLE(metrics, ZMOD_METRIC_VAR(level, struct state, level));
#elif CASE == 7
ZMOD_METRIC_TABLE(metrics, ZMOD_METRIC_VAR(high, struct state, high));
#elif CASE == 8
ZMOD_METRIC_TABLE(metrics, ZMOD_METRIC_FN(fn, fn));
#elif CASE == 9
ZMOD_METRIC_TABLE(metrics, ZMOD_METRIC_VAR(level, struct odd, level));
#endif
