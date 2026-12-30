/* Stock calls of the monitor service (router.cc, zmon.cc): the MIDI TX ring
 * indices fw_midi_tx_wr 0x01003ddc and fw_midi_tx_rd 0x01003dd8, fw_midi_tx
 * 0x0001b9d0, which keeps the last reply in midi_reply, the original
 * fw_midi_rx_byte 0x0001b4f8, never reached, and the ROM reboot
 * bfrom_SysControl 0xef000038, counted in boots. Include before the
 * firmware sources. */
#ifndef TEST_STOCK_MONITOR_H
#define TEST_STOCK_MONITOR_H
#include <assert.h>
#include <string.h>
#include "wire/zlink.h"

static unsigned fw_midi_tx_wr, fw_midi_tx_rd;
static uint8_t midi_reply[ZL_MAX_WIRE];
static unsigned midi_length, boots;

static void fw_midi_tx(unsigned n, const uint8_t *p)
{
    memcpy(midi_reply, p, n);
    midi_length = n;
}

static void fw_midi_rx_byte_orig(unsigned b) { (void)b; assert(0); }

static unsigned bfrom_SysControl(unsigned flags, void *p, void *q)
{
    assert(flags == 6 && !p && !q);
    ++boots;
    return 1;
}

/* Empty TX ring, no reply, no reboot. */
static void stock_monitor_reset(void)
{
    fw_midi_tx_wr = fw_midi_tx_rd = 0;
    midi_length = boots = 0;
}

#endif
