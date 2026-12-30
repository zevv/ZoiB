#include "zoia.h"

extern "C" const zdesc_t *zoib_null_get(void);

/* The hidden ID 250 has no template until ZBASE activates its proxy. */
const zdesc_t *zoib_null_get(void)
{
    return 0;
}

/* Only a guard target: the stock mock getter is in reclaimed code. */
#define STOCK_MOCK_GETTER (*(zdesc_get_fn)fw_mock_site)
ZHOOK_CALL(fw_hook_lookup, STOCK_MOCK_GETTER, zoib_null_get);
