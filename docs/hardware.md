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
6. **RAM:** watch the UART for `[heap] cart started: ... free; stack N / 20480`.
   The numbers should match the table below.

## RAM budget (RP2040, 264 KB)

Measured, not estimated. Static RAM comes from the firmware ELF. Cart
figures come from `cartcheck` built for the Cortex-M0+, which uses the same
compiler, newlib and wasm3 build as the firmware. Both are enforced (see below).

| Item | Size |
|------|-----:|
| RGB332 framebuffer 320×240 | 75 KB |
| Main-loop / cart native stack (MPU-guarded, + 1 KB guard) | 20 KB |
| Audio ring, PicoDVI, FatFs, NES tables, SDK, RAM code | ~31 KB |
| **Heap left for the cart** | **134 KB** (`[heap]` on the UART) |
| …the cart's budget (wasm3 runtime, 8 KB value stack, 64 KB linear memory, compiled code) | 120 KB; Hello Retro uses 114 KB |
| …the firmware's own reserve while a cart runs | 8 KB |

SD carts and NES ROMs run from a CRC-tagged slot in flash at 2 MB, copied
from the card on first launch, so they cost no RAM for their code. The game
list (9 KB) is on the heap only while the menu shows. The audio DMA and
callback buffers live in the scratch RAM banks. The SDK's soft-float
routines run from flash (`firmware/linker/`).

Enforcement: `tools/check_fw_ram.py` fails the firmware build if static RAM
grows into the cart budget. The `conformance_*` tests on the Cortex-M0+ build
fail if a shipped cart exceeds 20 KB of stack or 120 KB of heap.

**Crashes.** The cart's stack has an MPU no-access region below it, so an
overflow faults instead of corrupting memory. A watchdog (3 s, fed every
frame) catches that fault and any hung cart, and reboots. The menu then shows
"THE GAME CRASHED" and doesn't autoboot that game again.

**NES mode** uses no Wasm runtime. The NES core allocates about 27 KB while a ROM
runs, and the ROM itself executes from a flash slot at offset 2 MB, written
from the SD card on first launch. The NES renderer and bus code live in SRAM
(about 7 KB, permanently). The 6502 interpreter runs from XIP flash. The UART
prints `[nes]` frame timings. If a frame takes more than 14 ms, the next one
is emulated without drawing.

A 16bpp framebuffer (150 KB) can't fit alongside a Wasm cart on the RP2040.
That's why this build uses RGB332. On an RP2350 (520 KB) build, set
`CONSOLE_FB_BPP=16` for full colour.


