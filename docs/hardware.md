# MadDeck v1 hardware: Waveshare RP2040-PiZero

## Bill of materials

| Part | Notes |
|------|-------|
| Waveshare RP2040-PiZero | RP2040 (2× Cortex-M0+, 264 KB SRAM), 16 MB QSPI flash, Mini-HDMI (DVI), microSD, USB-C, 40-pin header |
| PCM5102A I2S DAC module | 3.5 mm line out. Needed because PIO-DVI carries no HDMI audio. |
| 2× SNES (or NES) controller sockets | Or cut extension cables. 3 signals + 3.3 V + GND each. |
| microSD card, FAT32, 1–32 GB | `/carts/*.cart`, `/saves/` is created automatically |
| Mini-HDMI → HDMI cable, 5 V USB-C supply | |
| Perfboard + female headers | to seat the PiZero |

## Pin map

All pins are defined in [`firmware/board_pins.h`](../firmware/board_pins.h).
If your wiring differs, change that one file.

| Function | GPIO | Header pin* | Notes |
|----------|-----:|------------:|-------|
| DVI TMDS D2 / D1 / D0 | 22 / 24 / 26 (+1 = negative) | onboard | PIO0. Config `waveshare_rp2040_pizero`, which ships with PicoDVI |
| DVI clock | 28 / 29 | onboard | |
| microSD SCK / MOSI(CMD) / MISO(DAT0) / CS(DAT3) | 10 / 11 / 12 / 15 | onboard | SPI1. ⚠ **verify against the schematic** |
| I2S BCK | 2 | 3 | PIO1 side-set |
| I2S LRCK (LCK) | 3 | 5 | must be BCK + 1 |
| I2S DIN | 4 | 7 | |
| Pad LATCH (shared) | 5 | 29 | |
| Pad CLOCK (shared) | 6 | 31 | |
| Pad P1 DATA | 7 | 26 | internal pull-up |
| Pad P2 DATA | 8 | 24 | internal pull-up |
| Debug UART TX / RX | 0 / 1 | 8 / 10 | 115200 8N1, prints heap and cart errors |

\* Header pins assume the Raspberry Pi layout (GPn sits where BCMn does on
a Pi). **The original spec listed GPIO 7 on pin 33 and GPIO 8 on pin 35.
On a Pi layout those pins are GPIO 13 and 19.** Check the Waveshare
silkscreen or schematic before you solder.

### PCM5102A module jumpers

* VIN → 3.3 V, GND → GND
* **SCK → GND** (the DAC makes its own system clock from BCK)
* FLT → GND, DEMP → GND, XSMT → 3.3 V (unmute), FMT → GND (I2S)

Most purple PCM5102A boards have solder bridges for these on the back. If
you hear nothing, check XSMT first.

### SNES socket pinout (looking into the controller plug)

```
 ___________________
| 1 2 3 4 | 5 6 7  )
 ‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾
1 = +3.3 V   2 = CLOCK   3 = LATCH   4 = DATA   5,6 = n/c   7 = GND
```

NES pads work too. The firmware detects them and maps NES A/B onto the SNES
A/B positions. Genuine pads and most clones run fine at 3.3 V, so no level
shifter is needed.

## Bring-up checklist

1. **Flash:** hold BOOT, plug USB, copy `build-fw/maddeck.uf2` to `RPI-RP2`.
2. **Video:** the MADDECK menu should appear on HDMI with no SD card inserted
   (it shows the built-in *Hello Retro* entry). If the screen is black, try
   another monitor. Some HDMI TVs reject 640×480 DVI without audio.
3. **Controllers:** move the menu cursor, press A to play.
4. **Audio:** music plays on the title screen through the PCM5102A.
5. **SD:** copy `build/carts/*.cart` to `/carts/` and reboot. If the menu says
   "NO SD CARD", the SD pins in `board_pins.h` are the first suspect.
6. **RAM:** watch the UART for `[heap] cart started: ... free`. The RP2040 is
   tight (see below).

## RAM budget (RP2040, 264 KB)

| Item | Size |
|------|-----:|
| RGB332 framebuffer 320×240 | 75 KB |
| PicoDVI TMDS buffers | ~12 KB |
| Audio ring + DMA + menu + stacks + FatFs | ~30 KB |
| Cart linear memory (fixed by the spec) | 64 KB |
| wasm3 runtime, value stack, lazily compiled code | ~50–60 KB for Hello Retro (estimated: 157 KB measured on 64-bit x86, where every slot is twice the size) |
| SD carts only: the cart's code bytes | code_size (13 KB for Hello Retro). The built-in cart runs straight from flash. |

**NES mode** uses no Wasm runtime. The NES core allocates about 27 KB while a ROM
runs, and the ROM itself executes from a flash slot at offset 2 MB, written
from the SD card on first launch. The NES renderer and bus code live in SRAM
(about 7 KB, permanently). The 6502 interpreter runs from XIP flash. The UART
prints `[nes]` frame timings. If a frame takes more than 14 ms, the next one
is emulated without drawing.

A 16bpp framebuffer (150 KB) can't fit alongside a Wasm cart on the RP2040.
That's why this build uses RGB332. On an RP2350 (520 KB) build, set
`CONSOLE_FB_BPP=16` for full colour.

Next steps if RAM runs out: copy SD carts into the spare 14 MB of flash
instead of RAM, and shrink `menu_t`.
