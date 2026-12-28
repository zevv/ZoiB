/* Stock views that the PANEL service reads (panel.c): fw_led_txbuf
 * 0x0111bdd4 with mode 1 and LED code 7, fw_ui_handlers 0x010cd954 with
 * handler 42, fw_display_txbuf 0x01030b30, fw_i2c_active 0x01117504 and
 * fw_display_packet 0x01030c5c. fw_i2c_start 0x00019364 only counts.
 * Include after panel.c, which defines struct fw_i2c_transfer. */
#ifndef TEST_STOCK_PANEL_H
#define TEST_STOCK_PANEL_H

const uint8_t fw_led_txbuf[90] = { 1, 0, 7, 8 }, fw_ui_handlers[16] = { 42 }, fw_display_txbuf[114];
volatile struct fw_i2c_transfer fw_i2c_active;
volatile uint8_t fw_display_packet[300];
static unsigned starts;

void fw_i2c_start(void) { ++starts; }

/* A display write in progress, no starts counted. */
static void stock_panel_reset(void)
{
    fw_i2c_active = (struct fw_i2c_transfer){ .direction = 2, .address = 0x5f, .data = fw_display_packet };
    for (unsigned i = 0; i < sizeof fw_display_packet; ++i) fw_display_packet[i] = 0;
    starts = 0;
}

#endif
