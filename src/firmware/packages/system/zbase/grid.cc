/*
 * Shift insert: shift + a press on an empty grid key opens the
 * picker of our sub-modules (picker.cc) for that key. A plain press
 * opens the module browser as before.
 *
 * Site: the stock grid press handler (0x827b0) calls fw_browser_open(key, 0)
 * at 0x82874 when the key holds no item and fw_ui_blocked() is 0. With shift
 * held, the stock UI event handler (0x81178) gives only the grid keys 8..31
 * and 34..38 to this path (0..7, 32, 33 and 39 go to the shift handler).
 *
 * The picker is independent: keep the stock category/index for Edit Module's
 * cancel path and use category level while the picker itself is open.
 */

#include "zoia.h"
#include "zbase_private.h"
#include "zmod_io.h"

extern "C" void hook_grid_empty(unsigned key, int arg);

void hook_grid_empty(unsigned key, int arg)
{
    if (!zmod_shift_down()) {
        fw_browser_open(key, arg);
        return;
    }

    fw_ui_mark_clear(0);
    fw_browser_state[0] = key;
    fw_browser_level = 0;
    zpick_open();
}

ZHOOK_CALL(fw_hook_grid_empty, fw_browser_open, hook_grid_empty);
