#include "zhistory.h"
#include "zpackage.h"

const zoib_ZHISTORY_v2 *sd_history ZOIB_IMPORTS;

zoib_result zhistory_attach(zhistory_writer *w, const int32_t *audio, unsigned capacity)
{
    return sd_history->attach(w, audio, capacity);
}

void zhistory_detach(zhistory_writer *w)
{
    sd_history->detach(w);
}

void zhistory_publish(zhistory_writer *w, unsigned id, unsigned next, unsigned valid)
{
    sd_history->publish(w, id, next, valid);
}

const zhistory_view *zhistory_read(unsigned id)
{
    return sd_history->read(id);
}
