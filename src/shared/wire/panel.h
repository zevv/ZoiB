#ifndef ZPANEL_PROTOCOL_H
#define ZPANEL_PROTOCOL_H

/* Read-only panel service. Request: [ZPANEL_PROTO, view, offset:u8, length:u8].
 * Length is 1..ZPANEL_MAX; the entire range must fit within the selected view.
 * Success returns exactly length raw bytes; failures use Z2 common errors.
 */
#define ZPANEL_SERVICE 0x13
#define ZPANEL_PROTO 2
#define ZPANEL_LEDS 1
#define ZPANEL_HANDLERS 2
#define ZPANEL_DISPLAY 3
#define ZPANEL_MAX 89
#define ZPANEL_LED_BYTES 90
#define ZPANEL_HANDLER_BYTES 16
#define ZPANEL_DISPLAY_BYTES 114

#endif
