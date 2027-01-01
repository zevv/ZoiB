#include "zhistory.h"
#include "zpackage.h"

const zoib_ZHISTORY_v2 *import_history ZOIB_IMPORTS;

zoib_result zhistory_attach(zhistory_writer *w, const int32_t *audio, unsigned capacity)
{
    return import_history->attach(w, audio, capacity);
}

void zhistory_detach(zhistory_writer *w)
{
    import_history->detach(w);
}

void zhistory_publish(zhistory_writer *w, unsigned id, unsigned next, unsigned valid)
{
    import_history->publish(w, id, next, valid);
}

const zhistory_view *zhistory_read(unsigned id)
{
    return import_history->read(id);
}
