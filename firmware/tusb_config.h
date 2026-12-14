/* tusb_config.h - TinyUSB as a USB *host* on the RP2040's own USB port (the
 * port labelled "USB" on the RP2040-PiZero), for game controllers and
 * keyboards. No device stack: the debug console is on UART0.
 *
 * The board's other port ("PIO-USB", GP6/GP7) would need Pico-PIO-USB, which
 * does not fit next to DVI video on the RP2040 (RAM and CPU). */
#ifndef MADDECK_TUSB_CONFIG_H
#define MADDECK_TUSB_CONFIG_H

#define CFG_TUSB_MCU             OPT_MCU_RP2040
#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS              OPT_OS_NONE
#endif
#define CFG_TUSB_DEBUG           0

/* TinyUSB's transfer buffers live in the 4 KB scratch X bank, not main RAM
 * (carts need that): the RP2040's USB controller has its own DPRAM, so these
 * are only ever touched by the CPU. */
#define CFG_TUSB_MEM_SECTION     __attribute__((section(".scratch_x.maddeck_usb")))

#define CFG_TUH_ENABLED          1
#define CFG_TUH_RPI_PIO_USB      0
#define BOARD_TUH_RHPORT         0
#define CFG_TUSB_RHPORT0_MODE    (OPT_MODE_HOST | OPT_MODE_FULL_SPEED)
#define CFG_TUD_ENABLED          0

/* Big enough for a DualShock 4's 500-byte HID report descriptor. */
#define CFG_TUH_ENUMERATION_BUFSIZE 512

#define CFG_TUH_HUB              1   /* a hub lets two pads share the port */
#define CFG_TUH_DEVICE_MAX       3   /* hub + two pads */
#define CFG_TUH_HID              4   /* HID interfaces (pads, keyboards) */
#define CFG_TUH_HID_EPIN_BUFSIZE 64
#define CFG_TUH_HID_EPOUT_BUFSIZE 8   /* we never send HID output reports */
#define CFG_TUH_CDC              0
#define CFG_TUH_MSC              0
#define CFG_TUH_VENDOR           0

#endif
