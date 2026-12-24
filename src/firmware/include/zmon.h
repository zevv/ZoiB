/* On-box MIDI v2 service subscription interface. */
#ifndef ZMON_H
#define ZMON_H

#include "ztypes.h"
#include "zoib_result.h"

/* The handler borrows an in-place payload buffer of ZL_MAX_PAYLOAD (89)
 * bytes for the call. Only the first length bytes (0..89) are request data.
 * On ZOIB_OK, set *reply_length to the number of raw reply bytes (0..89).
 * On error, the dispatcher ignores handler output; error replies carry
 * only a nonzero u16le result with the error flag. One-way requests call
 * the same handler without sending a reply. The handler sees no frame
 * header and owns its service's version, op and argument validation. */
typedef zoib_result (*zoib_midi_handler)(uint8_t *payload, unsigned length,
                                        unsigned *reply_length);

struct zoib_MIDI_v2 {
    /* Register one service ID (0..63). Null handlers and out-of-range IDs
     * return ZOIB_EINVAL; occupied IDs return ZOIB_EBUSY. */
    zoib_result (*subscribe)(unsigned service, zoib_midi_handler handler);
};

#endif
