#ifndef MADDECK_USB_PAD_H
#define MADDECK_USB_PAD_H
#include <stdint.h>

/* USB game controllers / keyboards on the board's "USB" port (USB host). */
void     usb_pad_init(void);
/* Runs the USB host stack. Call once per frame. Enumerating a newly plugged
 * device blocks for about a second (TinyUSB's bare-metal debounce delays). */
void     usb_pad_task(void);
/* cart_pad_button_t bits for player 0/1 from USB devices. */
uint16_t usb_pad_get(int player);
/* Number of USB pads currently assigned to a player. */
int      usb_pad_count(void);

#endif
