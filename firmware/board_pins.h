/* board_pins.h - every GPIO the MadDeck firmware touches, in one place.
 * Target: Waveshare RP2040-PiZero. See docs/hardware.md for wiring.
 *
 * Checked against the Waveshare schematic (RP2040-PiZero-Schematic.pdf).
 * The 40-pin header is NOT in Raspberry Pi BCM order: header pin 7 is GP14,
 * pin 8 is GP4, and so on. The pin numbers below are the physical header
 * pins of this board.
 *
 * Taken by the board itself (do not reuse):
 *   GP2/GP3    HDMI DDC (SDA/SCL, 2.2k pull-ups)    GP16   HDMI CEC
 *   GP6/GP7    "PIO-USB" port D+/D-                 GP18-21 microSD slot
 *   GP22-29    DVI TMDS pairs                       GP0/GP1 UART0 debug
 * The port labelled "USB" is the RP2040's own USB: MadDeck runs it as a USB
 * host for game controllers (see usb_pad.c).
 */
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

/* ---- DVI / Mini-HDMI (onboard, PIO0, GPIO 22-29) --------------------------
 * PicoDVI ships this exact board config: TMDS D0/D1/D2 = GP26/24/22,
 * clock = GP28, pairs not inverted. */
#define MADDECK_DVI_CFG          waveshare_rp2040_pizero

/* ---- microSD slot (onboard, TF-110 "J3") ----------------------------------
 * Schematic: SD_SCK = GP18, SD_MOSI = GP19, SD_MISO = GP20, SD_CS = GP21,
 * i.e. the RP2040's SPI0 (DAT1/DAT2 are only pulled up). */
#define MADDECK_SD_SPI           spi0
#define MADDECK_SD_PIN_SCK       18
#define MADDECK_SD_PIN_MOSI      19
#define MADDECK_SD_PIN_MISO      20
#define MADDECK_SD_PIN_CS        21
#define MADDECK_SD_BAUD          (25 * 1000 * 1000)

/* ---- PCM5102A I2S DAC (PIO1). BCK and LRCK must be consecutive. ---------- */
#define MADDECK_I2S_PIO          pio1
#define MADDECK_I2S_PIN_BCK      10  /* header pin 23 */
#define MADDECK_I2S_PIN_LRCK     11  /* header pin 19 (= BCK + 1, required) */
#define MADDECK_I2S_PIN_DIN      9   /* header pin 32 */

/* ---- SNES/NES controller ports (3.3 V) ------------------------------------ */
#define MADDECK_PAD_PIN_LATCH    12  /* header pin 21, shared */
#define MADDECK_PAD_PIN_CLOCK    13  /* header pin 33, shared */
#define MADDECK_PAD_PIN_DATA_P1  14  /* header pin 7 */
#define MADDECK_PAD_PIN_DATA_P2  15  /* header pin 29 */

#endif
