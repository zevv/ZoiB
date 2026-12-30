#include "jack_api.h"
#include <dlfcn.h>
#include <stdio.h>

struct jack_api jack;

/* Foreground only, before opening the first client. MIDI and capture can
 * coexist, so retain the immutable table and the library until exit. */
bool jack_load(void)
{
    if (jack.client_open) {
        return true;
    }
    void *lib = dlopen("libjack.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        fprintf(stderr, "JACK unavailable: %s\n", dlerror());
        return false;
    }
    struct jack_api api;
#define JACK_RESOLVE(name) \
    if (!(api.name = (decltype(api.name))dlsym(lib, "jack_" #name))) { \
        fprintf(stderr, "JACK unavailable: missing jack_" #name "\n"); \
        dlclose(lib); \
        return false; \
    }
    JACK_FUNCTIONS(JACK_RESOLVE)
#undef JACK_RESOLVE
    jack = api;
    return true;
}
