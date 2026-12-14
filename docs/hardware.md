# MadDeck v1 hardware: Waveshare RP2040-PiZero

## Bill of materials

| Part | Notes |
|------|-------|
| Waveshare RP2040-PiZero | RP2040 (2× Cortex-M0+, 264 KB SRAM), 16 MB QSPI flash, Mini-HDMI (DVI), microSD, USB-C, 40-pin header |
| PCM5102A I2S DAC module | 3.5 mm line out. Needed because PIO-DVI carries no HDMI audio. |
| USB controller *or* 2× SNES (or NES) controller sockets | USB: GameSir, Xbox 360/One-style (XInput), DualShock 4/5, most HID pads, or a USB keyboard. SNES sockets: or cut extension cables, 3 signals + 3.3 V + GND each. |
| USB-C "Y" power splitter (power + data) | For a USB controller: one leg to the 5 V supply, one to the controller, the plug into the board's **USB** port. |
| microSD card, FAT32 or exFAT | Games in the card's root or in `/carts/`. `/saves/` is created automatically |
| Mini-HDMI → HDMI cable, 5 V USB-C supply | |
| Perfboard + female headers | to seat the PiZero |

## Pin map

All pins are defined in [`firmware/board_pins.h`](../firmware/board_pins.h).
If your wiring differs, change that one file. The onboard pins (DVI, microSD,
both USB ports) were checked against the Waveshare
[schematic](https://files.waveshare.com/wiki/RP2040-PiZero/RP2040-PiZero-Schematic.pdf).

| Function | GPIO | Header pin* | Notes |
|----------|-----:|------------:|-------|
| DVI TMDS D2 / D1 / D0 | 22 / 24 / 26 (+1 = negative) | onboard | PIO0. Config `waveshare_rp2040_pizero`, which ships with PicoDVI |
| DVI clock | 28 / 29 | onboard | |
| microSD SCK / MOSI(CMD) / MISO(DAT0) / CS(DAT3) | 18 / 19 / 20 / 21 | onboard | SPI0 |
| USB controller | — | port **USB** | the RP2040's own USB, run as USB host (TinyUSB) |
| I2S BCK | 10 | 23 | PIO1 side-set |
| I2S LRCK (LCK) | 11 | 19 | must be BCK + 1 |
| I2S DIN | 9 | 32 | |
| Pad LATCH (shared) | 12 | 21 | |
| Pad CLOCK (shared) | 13 | 33 | |
| Pad P1 DATA | 14 | 7 | internal pull-up |
| Pad P2 DATA | 15 | 29 | internal pull-up |
| Debug UART TX / RX | 0 / 1 | 27 / 28 | 115200 8N1, prints heap, SD, USB and cart errors |
| 3.3 V / 5 V / GND | | 1, 17 / 2, 4 / 6, 9, 14, 20, 25, 30, 34, 39 | |

\* **The header is not in Raspberry Pi order.** Its GPIO numbers differ from a
Pi's BCM numbers on the same pin (pin 7 is GP14, pin 8 is GP4, ...). The
numbers above are this board's, from its schematic.

Pins the board already uses, so don't wire anything else to them: GP2/GP3
(HDMI DDC), GP16 (HDMI CEC), GP6/GP7 (the "PIO-USB" port), GP18–21 (microSD)
and GP22–29 (DVI).

### USB controllers

**Plug the controller into the port labelled `USB`, and power into the
port labelled `PIO-USB`.** A controller in `PIO-USB` does nothing.

The `USB` port is the RP2040's own USB port, and MadDeck runs it as a USB
host. `PIO-USB` (GP6/GP7) carries power only: a software USB host there
(Pico-PIO-USB) doesn't fit next to DVI video in the RP2040's RAM. Either port
can power the board. To power it through `USB` instead, use a USB-C
**Y splitter** there: power supply on one leg, controller on the other.

Supported:

* **XInput pads** (Xbox 360 and Xbox One protocol). Most wired PC pads speak
  it: GameSir, 8BitDo in X mode, PowerA, PDP. GameSir pads use it when
  plugged into a PC, which is their default "PC/X-input" mode.
* **HID gamepads**: DualShock 4/5, SNES-style USB pads, Switch-style HID
  pads, GameSir in Android/DInput mode.
* **USB keyboards**, with the same keys as the simulator.
* A **USB hub** for two pads. The first pad plugged in is player 1.

Buttons map by position: the bottom face button is SNES B, right is A, left is
Y, top is X. Shoulders and triggers are L/R. The left stick works as the
D-pad. Holding the Xbox/Guide button for 1 s returns to the menu, like
Select+Start. USB pads and SNES pads work together: player 1 is USB pad 1 OR
SNES port 1.

The UART prints `usb: ...` lines when a device is connected and what it was
recognised as. If a pad isn't recognised, send that line.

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
3. **Controllers:** plug a USB pad into the port labelled **USB** (power in
   **PIO-USB**, see above). The
   UART shows `usb: XInput pad ... -> player 1`. Move the menu cursor, then
   press A to play.
4. **Audio:** music plays on the title screen through the PCM5102A.
5. **SD:** copy games to the card (root or `/carts/`). If the menu says "NO SD
   CARD", the UART prints `SD mount failed: FatFs error N`.
6. **RAM:** watch the UART for `[heap] cart started: ... free; stack N / 20480`.
   The numbers should match the table below.

## RAM budget (RP2040, 264 KB)

Measured, not estimated. Static RAM comes from the firmware ELF. Cart
figures come from `cartcheck` built for the Cortex-M0+, which uses the same
compiler, newlib and wasm3 build as the firmware. Both are enforced (see below).

| Item | Size |
|------|-----:|
| RGB332 framebuffer 320×240 | 75 KB |
| Main-loop / cart native stack (MPU-guarded, + 1 KB guard, first in RAM so its 1 KB alignment wastes nothing) | 21 KB |
| Audio ring, PicoDVI, FatFs, TinyUSB host, NES tables, SDK, RAM code | ~32 KB |
| **Heap left for the cart** | **133 KB** (`[heap]` on the UART) |
| …the cart's budget (wasm3 runtime, 8 KB value stack, 64 KB linear memory, compiled code) | 120 KB; Hello Retro uses 114 KB |
| …the firmware's own reserve while a cart runs | 8 KB |

SD carts and NES ROMs run from a CRC-tagged slot in flash at 2 MB, copied
from the card on first launch, so they cost no RAM for their code. The game
list (9 KB) is on the heap only while the menu shows. The audio DMA and
callback buffers, and the USB host's transfer buffers, live in the scratch RAM banks. The SDK's soft-float
routines run from flash (`firmware/linker/`).

Enforcement: `tools/check_fw_ram.py` fails the firmware build if static RAM
grows into the cart budget. The `conformance_*` tests on the Cortex-M0+ build
fail if a shipped cart exceeds 20 KB of stack or 120 KB of heap.

**Crashes.** The cart's stack has an MPU no-access region below it, so an
overflow faults instead of corrupting memory. A watchdog (5 s, fed every
frame) runs all the time: in the menu, while a game loads and while it plays.
A hang anywhere, a hard fault on either core, or an SDK/TinyUSB/PicoDVI
`panic()` restarts the board. What happened is kept in RAM that survives the
reset (`firmware/maddeck_crash.c`): the faulting PC, the panic message, or what
core 0 was doing when it stopped ("COPYING THE GAME TO FLASH", "TALKING TO A
USB DEVICE", ...). The next boot shows it on screen and on the UART, and
doesn't autoboot. START, or 15 seconds, goes to the menu.

**Video (core 1)** runs only from RAM: PicoDVI's encoder and IRQ handler, the
scanline callback, and RAM copies of the SDK's interpolator helpers (`--wrap`).
`tools/check_core1_ram.py` fails the build if anything core 1 can reach lives
in flash. Core 1 also has bus priority and a 2 KB stack (its high-water mark
is in the `[heap]` lines). So the picture can't stall when core 0 hammers the
XIP flash (USB, SD, NES), and core 0 can erase and program the flash slot while
HDMI keeps running. The scanline callback never blocks in its IRQ: a late line
shows once as a red line instead of deadlocking core 1.

**NES mode** uses no Wasm runtime. The NES core allocates about 27 KB while a ROM
runs, and the ROM itself executes from a flash slot at offset 2 MB, written
from the SD card on first launch. The NES renderer and bus code live in SRAM
(about 7 KB, permanently). The 6502 interpreter runs from XIP flash. The UART
prints `[nes]` frame timings. If a frame takes more than 14 ms, the next one
is emulated without drawing.

A 16bpp framebuffer (150 KB) can't fit alongside a Wasm cart on the RP2040.
That's why this build uses RGB332. On an RP2350 (520 KB) build, set
`CONSOLE_FB_BPP=16` for full colour.


