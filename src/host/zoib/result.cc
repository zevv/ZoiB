#include "result.h"
#include <stdio.h>

void diagnose(const char *where, zoib_result rc)
{
    fprintf(stderr, "%s: %s (%u)\n", where, zoib_strerror(rc), (unsigned)rc);
}

zoib_result flush_output(void)
{
    return fflush(stdout) || ferror(stdout) ? ZOIB_EIO : ZOIB_OK;
}

int exit_code(zoib_result rc)
{
    switch (rc) {
    case ZOIB_OK: return 0;
    case ZOIB_EINVAL: return 2;
    case ZOIB_ETIMEDOUT: return 3;
    case ZOIB_EINTEGRITY: return 5;
    case ZOIB_EBUSY:
    case ZOIB_ENOENT:
    case ZOIB_ENOTSUP:
    case ZOIB_ESTALE:
    case ZOIB_EMISSING:
    case ZOIB_EABI:
    case ZOIB_EPROVIDER:
    case ZOIB_EGUARD:
    case ZOIB_EREBOOT:
    case ZOIB_ERESIDENT:
    case ZOIB_ENOSERVICE:
    case ZOIB_EVERSION:
    case ZOIB_EEXIST:
    case ZOIB_ENOTREADY:
    case ZOIB_ELIMIT:
    case ZOIB_EQUARANTINED:
    case ZOIB_ETICKET:
    case ZOIB_EMODULE:
    case ZOIB_EOPTIONS:
    case ZOIB_EWIRING:
    case ZOIB_ECAPTURE:
    case ZOIB_ERESTORED:
    case ZOIB_ELOST:
    case ZOIB_ESUPERSEDED:
    case ZOIB_ECONFLICT:
    case ZOIB_EREVISION:
    case ZOIB_EPLACEMENT:
    case ZOIB_ECONNECTED:
    case ZOIB_EEDIT:
    case ZOIB_EDIRFULL:
        return 4;
    default: return 1;
    }
}
