/* Link this adapter only for modules that call the musical-time service. */

#include "zmod_api.h"
#include "zpackage.h"

const struct zoib_ZTIME_v2 *import_time ZOIB_IMPORTS;

zoib_result zmod_time_acquire(struct ztime_publisher *publisher, uint32_t *owner)
{
    return import_time->acquire(publisher, owner);
}

zoib_result zmod_time_release(struct ztime_publisher *publisher, uint32_t owner)
{
    return import_time->release(publisher, owner);
}

zoib_result zmod_time_enter(struct ztime_cursor *cursor, enum ztime_dispatch *dispatch)
{
    return import_time->enter(cursor, dispatch);
}

zoib_result zmod_time_publish(struct ztime_publisher *publisher, uint32_t owner,
                              unsigned id, const struct ztime_position *position)
{
    return import_time->publish(publisher, owner, id, position);
}

zoib_result zmod_time_read(unsigned id, enum ztime_status *status, struct ztime_sample *sample)
{
    return import_time->read(id, status, sample);
}
