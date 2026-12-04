/* board_pins.h - every GPIO the MadDeck firmware touches, in one place.
 * Target: Waveshare RP2040-PiZero. See docs/hardware.md for wiring.
 *
 * Header pin numbers assume the board follows the Raspberry Pi 40-pin
 * layout with GPn on the Pi's BCMn position. VERIFY against the Waveshare
 * schematic before soldering: the original spec listed GPIO7 on pin 33 and
 * GPIO8 on pin 35, which does not match the Pi layout (pin 26 / pin 24).
 */
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

/* ---- DVI / Mini-HDMI (onboard, PIO0, GPIO 22-29) --------------------------
 * PicoDVI ships this exact board config: TMDS D0/D1/D2 = GP26/24/22,
 * clock = GP28, pairs not inverted. */
#define MADDECK_DVI_CFG          waveshare_rp2040_pizero

/* ---- microSD slot (onboard) -----------------------------------------------
 * Spec: slot is wired to GPIO 10-15. We drive it in SPI mode on SPI1:
 *   GP10 = CLK/SCK, GP11 = CMD/MOSI, GP12 = DAT0/MISO, GP15 = DAT3/CS
 * (GP13/14 = DAT1/DAT2 are unused in SPI mode). VERIFY with the schematic. */
#define MADDECK_SD_SPI           spi1
#define MADDECK_SD_PIN_SCK       10
#define MADDECK_SD_PIN_MOSI      11
#define MADDECK_SD_PIN_MISO      12
#define MADDECK_SD_PIN_CS        15
#define MADDECK_SD_BAUD          (25 * 1000 * 1000)

/* ---- PCM5102A I2S DAC (PIO1). BCK and LRCK must be consecutive. ---------- */
#define MADDECK_I2S_PIO          pio1
#define MADDECK_I2S_PIN_BCK      2   /* header pin 3 */
#define MADDECK_I2S_PIN_LRCK     3   /* header pin 5  (= BCK + 1, required) */
#define MADDECK_I2S_PIN_DIN      4   /* header pin 7 */

/* ---- SNES/NES controller ports (3.3 V) ------------------------------------ */
#define MADDECK_PAD_PIN_LATCH    5   /* header pin 29, shared */
#define MADDECK_PAD_PIN_CLOCK    6   /* header pin 31, shared */
#define MADDECK_PAD_PIN_DATA_P1  7   /* header pin 26 on Pi layout (spec said 33) */
#define MADDECK_PAD_PIN_DATA_P2  8   /* header pin 24 on Pi layout (spec said 35) */

#endif
