# MadDeck: an open-source retro console

A tiny, fully open game console built on a **Waveshare RP2040-PiZero**. It has
HDMI video at 320×240 and 60 Hz, 44.1 kHz stereo I2S audio (through an add-on
DAC, see [Sound](#sound-add-a-pcm5102a-dac)), two SNES/NES
controller ports, and games ("carts") on a microSD card.

Carts are **WebAssembly MVP** modules that use a frozen, 11-function C API
(`spec/cart_v1.h`). A cart never touches hardware, so the same `.cart` file
runs on the desktop simulator today, on the RP2040 tonight, and on whatever
hardware comes later.

> **Disclaimer: use at your own risk.** MadDeck's firmware, hardware design,
> tools and source code are provided "as is", without warranty of any kind.
> Maddog Games is not responsible for any damage caused by flashing a board
> or by using this open-source code, including damage to boards, controllers,
> SD cards, TVs or other equipment, and loss of data.

> **Plugging in a USB controller:** the board has two USB-C ports. The
> controller goes in the port labelled **`USB`**. Power goes in the other
> port, labelled **`PIO-USB`**. A controller plugged into `PIO-USB` does
> nothing. See [Controllers](#controllers).

## Game compatibility (incl. maddoggames.com)

MadDeck also plays the ROM releases sold on
[maddoggames.com](https://maddoggames.com), for example *Neon Shore*:

| Game file | Built for | RP2040 console | Simulator / Linux PC |
|-----------|-----------|:--------------:|:--------------------:|
| `.cart` | MadDeck (Wasm) | ✅ | ✅ |
| `.nes` | NES: Neon Shore NES and homebrew (mappers 0, 1, 2, 3) | ✅ built-in NES core* | ✅ built-in NES core |
| `.sfc` / `.smc` | Super Nintendo: Neon Shore SNES | ❌ too slow | ✅ libretro core, see [below](#snes-and-genesis-games-pc--linux) |
| `.md` / `.gen` / `.smd` / `.bin` | Sega Genesis / Mega Drive | ❌ too slow | ✅ libretro core, see [below](#snes-and-genesis-games-pc--linux) |

\* Tested in the simulator: Neon Shore matches the reference NES core in
1,699 of 1,700 frames (identical, or 1–2 frames apart during loading). On the
RP2040 itself the NES core still needs testing on real hardware for speed (see Status).

**Why no SNES or Genesis on the RP2040?** Those consoles need a 16-bit CPU
plus a separate sound CPU, and custom video chips. That's many times what a
Cortex-M0+ can emulate in real time. The RP2040 console lists those ROMs but
explains they need the PC/Linux build. A Linux single-board computer (e.g. a
Raspberry Pi) running `console_sim` full-screen is the route to a 16-bit
MadDeck.

```
spec/        cart_v1.h: the frozen v1 API + 64-byte .cart header
sdk/         cart_rt.c (guest runtime), cart.cmake (add_cart), font5x7.h
host/        portable console core shared by sim + firmware:
             cart validation, rasterizer, boot menu, wasm3 bridge, audio ring,
             nes/ (NES core: scanline PPU, integer APU, mappers 0-3)
sim/         SDL2 desktop simulator (console_sim) + libretro frontend
firmware/    RP2040-PiZero firmware: PicoDVI, I2S DAC, SNES pads, FatFs
examples/    hello_retro: arcade shooter, 2P co-op, chiptune, high-score save
tools/       pack_cart.py (pack/inspect .cart), gen_font.py, flash.sh
docs/        cart_format.md (normative ABI), hardware.md (BOM, wiring, bring-up)
third_party/ wasm3 v0.5.0, PicoDVI, pico-sdk, no-OS-FatFS (git submodules),
             libretro.h (MIT, for SNES/Genesis cores in the simulator)
```

## Quick start (Debian/Ubuntu)

```sh
sudo apt install cmake ninja-build libsdl2-dev clang lld python3 \
                 gcc-arm-none-eabi libnewlib-arm-none-eabi
git submodule update --init third_party/wasm3 third_party/PicoDVI \
                            third_party/fatfs_sd third_party/pico-sdk
git -C third_party/pico-sdk submodule update --init lib/tinyusb   # USB controllers

# Simulator + example carts
cmake -S . -B build -G Ninja && cmake --build build
./build/sim/console_sim build/carts/hello_retro.cart   # straight into the game
./build/sim/console_sim build/carts                    # boot menu
ctest --test-dir build                                 # packer + headless smoke test

# Firmware (Waveshare RP2040-PiZero)
cmake -S firmware -B build-fw -G Ninja && cmake --build build-fw
# hold BOOT, plug in USB, copy build-fw/maddeck.uf2 to the RPI-RP2 drive
```

The firmware has *Hello Retro* built in, so it boots into something playable
with no SD card. For more games, see [Putting games on the SD card](#putting-games-on-the-sd-card).

## Flashing the firmware to the board

**Easiest: flash from your browser.** Open the
[MadDeck web flasher](https://maddoggames.com/maddeck/flash/) in Chrome or
Edge, hold BOOT while plugging in the board, then click Connect and Flash.
It writes a prebuilt `maddeck.uf2` over WebUSB and verifies it. To build and
flash the firmware yourself, read on.

The RP2040 has a USB bootloader in ROM, so it can't be bricked and needs no
special programmer. All you need is a USB-C data cable. Some cables only carry
power; if no drive appears, try another cable.

### 1. Build the firmware

```sh
git submodule update --init third_party/wasm3 third_party/PicoDVI \
                            third_party/fatfs_sd third_party/pico-sdk
git -C third_party/pico-sdk submodule update --init lib/tinyusb   # USB controllers
cmake -S firmware -B build-fw -G Ninja
cmake --build build-fw
ls -l build-fw/maddeck.uf2        # this is the file you flash
```

The first configure downloads and builds the SDK's `picotool` helper. It's
used to produce the `.uf2` file, so the first build takes a few minutes.

### 2. Put the board in BOOTSEL (USB drive) mode

1. Unplug the board from USB.
2. Hold down the **BOOT** button.
3. Keeping it held, plug the USB-C cable into the board's RP2040 USB port and
   into your PC. Then release BOOT.
4. A USB drive called **`RPI-RP2`** appears. It contains `INDEX.HTM` and
   `INFO_UF2.TXT`.

If the board has a **RESET** button, there's a shortcut with the cable left
plugged in: hold BOOT, tap RESET, release BOOT.

### 3. Copy the firmware

**Drag and drop:** copy `build-fw/maddeck.uf2` onto the `RPI-RP2` drive.

**From a terminal** (most desktops mount the drive under `/media/$USER`):

```sh
cp build-fw/maddeck.uf2 /media/$USER/RPI-RP2/ && sync
```

On a desktop that doesn't auto-mount:

```sh
lsblk                                   # find the ~128 MB RPI-RP2 device, e.g. /dev/sdb1
udisksctl mount -b /dev/sdb1
cp build-fw/maddeck.uf2 /media/$USER/RPI-RP2/ && sync
```

**Or with the script**, which builds, waits for the board and copies (no sudo):

```sh
tools/flash.sh      # then hold BOOT and plug in the board
```

Once the copy finishes, the drive disappears by itself and the board reboots
into MadDeck. That's normal. Your OS may warn that the drive was "not ejected
properly"; you can ignore it.

**Alternative: picotool.** Install picotool with
`sudo apt install picotool`. The copy the SDK builds in `build-fw/` has no
USB support. Put the board in BOOTSEL mode, then run:

```sh
sudo picotool load -x build-fw/maddeck.uf2   # -x: run it after flashing
sudo picotool info -a                        # show what's on the board
```

### 4. Check that it works

1. Connect HDMI (Mini-HDMI on the board). Plug power into the port labelled
   **`PIO-USB`**, which leaves the port labelled **`USB`** free for the controller.
2. The **MADDECK** boot menu should appear within a second or two. It lists
   the built-in *Hello Retro*, even without an SD card.
3. Plug in a controller (see [Controllers](#controllers)) and press A to play.
   Music plays through the PCM5102A line-out, if you've added one (see
   [Sound](#sound-add-a-pcm5102a-dac)).

### Controllers

The board has two USB-C ports, labelled **`USB`** and **`PIO-USB`** on the
board:

| Port label | Plug in |
|---|---|
| **`USB`** | **the controller** |
| **`PIO-USB`** | **the power supply** (5 V USB-C) |

> ⚠ **Plug the controller into the port labelled `USB`, not the power port.**
> A controller in `PIO-USB` does nothing: the RP2040 can only run a USB
> controller on its own USB port (`USB`). The `PIO-USB` port can't be driven
> while HDMI video runs, so it only supplies power.

Both ports can power the board. If you want to keep power on the `USB` port
(for example, one power supply and nothing in `PIO-USB`), use a **USB-C Y
splitter** on `USB`: power on one leg, controller on the other. For
flashing, use the `USB` port as usual (see above).

* **GameSir and other wired PC pads** (XInput / Xbox 360 / Xbox One protocol).
  On a GameSir, use the wired **PC / X-input mode**, which is the default
  over a cable.
* **DualShock 4 / DualSense**, SNES-style USB pads, and most HID gamepads.
* A **USB keyboard**: arrows, Z = B, X = A, A = Y, S = X, Q/W = L/R,
  Enter = Start, Backspace = Select.
* Two USB pads through a USB hub, and/or SNES/NES pads wired to the header
  (`docs/hardware.md`).

The Xbox/Guide button, or Select+Start held for 1 s, returns to the menu.

To add games, see the next section.

### Sound: add a PCM5102A DAC

**The RP2040-PiZero has no audio output, and HDMI carries no sound.** The
board sends a plain DVI signal over the HDMI cable, and DVI has no audio. To
hear the games, add a **PCM5102A I2S DAC module**: the small purple board sold
as "GY-PCM5102", about $5–10. Its 3.5 mm jack goes to powered speakers,
headphones, or your TV's or amplifier's AUX input. The firmware already sends
44.1 kHz stereo to it, so you only need to wire it up.

You need the module and 6 female-to-female jumper wires.

```
  RP2040-PiZero 40-pin header                PCM5102A module
                                           ┌──────────────────┐
  pin 1   3.3 V  ──────────────────────────┤ VIN              │
  pin 6   GND    ──────────────────────────┤ GND              │
  pin 9   GND    ──────────────────────────┤ SCK              │
  pin 23  GP10   ──────────────────────────┤ BCK   (bit clock)│
  pin 32  GP9    ──────────────────────────┤ DIN   (data)     │
  pin 19  GP11   ──────────────────────────┤ LCK   (word clk) ├──( 3.5 mm )──► speakers
                                           └──────────────────┘
```

Pin 1 is usually marked by a square solder pad or a "1" on the silkscreen. Odd-numbered pins (1, 3, 5, ...) are in one
row and even-numbered pins (2, 4, 6, ...) in the other.

| PCM5102A | Board signal | Header pin |
|----------|--------------|-----------:|
| VIN | 3.3 V | 1 |
| GND | GND | 6 |
| SCK | GND | 9 (or any GND) |
| LCK (LRCK) | GP11, I2S word clock | 19 |
| BCK | GP10, I2S bit clock | 23 |
| DIN | GP9, I2S data | 32 |

Settings on the module (solder pads on the back of most purple boards; many
ship set like this already):

| Pad | Set to | Why |
|-----|--------|-----|
| SCK | GND (front bridge pad, or the wire above) | the DAC makes its own clock from BCK |
| FLT | L (low) | normal filter |
| DEMP | L (low) | no de-emphasis |
| XSMT | **H (high)** | unmute. **If you hear nothing, check this first.** |
| FMT | L (low) | I2S format |

Power the board and the menu or game music plays from the jack. The pin
numbers are this board's own: its header isn't in Raspberry Pi order. All
pins are in `firmware/board_pins.h`, and `docs/hardware.md` has the full
pin map.

### Serial debug console (optional)

USB serial is disabled; video and audio need the CPU time. Debug output goes
to **UART0** at 115200 baud, 8N1. Use a **3.3 V** USB-UART adapter:

| Adapter | Board |
|---------|-------|
| RX | GP0 (UART TX, header pin 27) |
| TX | GP1 (UART RX, header pin 28) |
| GND | any GND |

```sh
sudo apt install picocom
picocom -b 115200 /dev/ttyUSB0
```

The board prints `MadDeck firmware`, the SD mount result (`SD mounted`,
`SD: N game(s) found`, or `SD mount failed: FatFs error N`), each USB device
(`usb: XInput pad (360) -> player 1`), cart errors, and `[heap] ... free`
lines. Send those if something misbehaves.

If the console ever freezes, it restarts by itself within 5 seconds and shows
**RESTARTED AFTER AN ERROR**, with what it was doing (for example "STOPPED
RESPONDING WHILE TALKING TO A USB DEVICE") or the error and its code address.
It then waits on that screen instead of starting the game again. Send a photo
of that screen.

### Troubleshooting

| Symptom | Fix |
|---------|-----|
| No `RPI-RP2` drive | Use a data cable. Hold BOOT *while* plugging in. Try another USB port. |
| Drive appears, but the copy does nothing | You copied the `.elf` or `.bin` file. Copy **`maddeck.uf2`**. |
| Black screen | Try another monitor or TV: some reject 640×480 DVI without HDMI audio. Check the Mini-HDMI cable. |
| Menu says "NO SD CARD" | Push the card in until it clicks. Try another card. The UART shows `SD mount failed: FatFs error N`. |
| Menu says "NO GAMES ON THE SD CARD" | Put the files in the card's root or in `carts/`, with the right extension (`.nes`, `.cart`, ...). |
| Controller does nothing | It must be in the port labelled **USB**, not PIO-USB (see [Controllers](#controllers)). On a GameSir, use PC/X-input mode. The UART shows what was detected. |
| No sound | The board has no audio of its own, and HDMI carries none: add a PCM5102A (see [Sound](#sound-add-a-pcm5102a-dac)). Already have one? Check XSMT is high, SCK→GND, and BCK/LCK/DIN on pins 23/19/32. |
| "CART ERROR: out of memory" | RAM limit. Send the `[heap]` UART lines. |
| "SNES/GENESIS NEEDS THE LINUX/PC BUILD" | Expected: 16-bit ROMs only run in `console_sim`. |
| "unsupported mapper N" | The NES core supports mappers 0–3 (NROM, MMC1, UxROM, CNROM). |
| Want to start completely fresh | In BOOTSEL mode run `sudo picotool erase`, or copy `flash_nuke.uf2` from the Raspberry Pi pico-examples, then flash again. SD-card saves aren't affected. |

To update, repeat steps 2 and 3. Games and saves on the SD card are kept.

## Putting games on the SD card

The SD card is the console's cartridge slot. One card can hold hundreds of
games, mixing MadDeck carts and NES ROMs.

### 1. Format the card (FAT32 or exFAT)

Any microSD card works, formatted as FAT32 or exFAT. Cards come formatted
that way from the factory. To reformat one:

```sh
lsblk                                   # find the card, e.g. /dev/sdb (check the size!)
sudo umount /dev/sdb1
sudo mkfs.vfat -F 32 -n MADDECK /dev/sdb1   # ERASES THE CARD
```

On Windows, use *Format… → FAT32*. On macOS, use Disk Utility with *MS-DOS (FAT)*.

### 2. Copy the games onto the card

Put games in the card's top folder, or in a `carts` folder if you want to keep
them apart from other files. Both are scanned.

```
SD card (FAT32 / exFAT)
├── neonshore.nes           ← a game right on the card works
├── carts/                  ← ...and so does the carts folder
│   ├── hello_retro.cart    ← MadDeck carts (from build/carts/)
│   ├── neonshore.nes       ← NES ROMs, e.g. from maddoggames.com
│   └── neonshore.sfc       ← listed, but plays only on the PC/Linux build
└── saves/                  ← created by the console. Keep it to keep your saves.
```

```sh
mkdir -p /media/$USER/MADDECK/carts
cp build/carts/*.cart ~/Downloads/neonshore.nes /media/$USER/MADDECK/carts/
sync && umount /media/$USER/MADDECK
```

* File names become the menu titles for ROMs (`neon_shore.nes` → "NEON SHORE").
  For `.cart` files, the title comes from inside the cart. Keep names under 80
  characters.
* The card's top folder and `carts` are scanned; other folders are not. Up
  to 64 games are listed.
* `.cart` files are checked with a CRC before they run. A damaged copy shows
  "CART ERROR: CRC mismatch" instead of crashing.

### 3. Saves

Each game gets one save file in `/saves/`, named after the game:
`/saves/Hello_Retro.sav` or `/saves/neonshore.sav`.
NES games with battery-backed RAM (Neon Shore saves at home) are written to
the card about half a second after the game saves. Back up the
`saves` folder to keep your progress. The simulator uses the same files in
`./saves/`, so you can copy them between the PC and the console.

## How the console boots

```
power on
  │
  ├─ RP2040 boot ROM loads the MadDeck firmware from the first 2 MB of QSPI flash
  ├─ clocks to 252 MHz, starts DVI video on core 1 (640×480 HDMI signal)
  ├─ starts I2S audio, the SNES ports and the USB controller port
  ├─ mounts the SD card (FAT32) ── no card? → menu with the built-in game;
  │                                 the console keeps checking, and starts the
  │                                 card's game as soon as you insert one
  ├─ scans / and /carts/ for .cart .nes .sfc .smc .md .gen .smd .bin (sorted A–Z)
  └─ MADDECK menu: "STARTING IN 3" ── plug and play, no buttons needed
        │  starts the game you played last, or the first game on the card
        │  (press any button during the countdown to pick a different one)
        ▼
     .cart  → CRC check → loaded into RAM → runs in the wasm3 sandbox
     .nes   → copied into spare flash (only when it changed, by CRC), then the
              NES core plays it from flash
     .sfc / .md … → "NEEDS THE LINUX/PC BUILD" message
        │
        │  hold Select + Start for 1 second
        ▼
     back to the menu (saves are flushed first)
```

**Plug and play:** put one game on the card, insert it, switch on. The game
starts about 3 seconds after power-on, with no buttons to press. With several
games, the console remembers the last one you played (`/saves/lastgame.txt`)
and boots back into it. Press any button during the countdown for the menu.

The first launch of a new or changed NES ROM takes a few seconds while it's
copied into flash. The HDMI picture may blink while that happens. Later
launches of the same ROM start instantly.

The simulator boots the same way with `--autoboot`.
`./build/sim/console_sim DIR` shows the menu for the games in `DIR`, and `./build/sim/console_sim game.nes` (or `.cart`,
`.sfc` …) starts a game directly.

## SNES and Genesis games (PC / Linux)

The simulator plays SNES and Genesis ROMs through a **libretro core**: a
standard plug-in emulator, loaded at run time. MadDeck itself ships no core.
Install one:

```sh
# SNES: bsnes-mercury (GPLv3), the same core the Neon Shore Linux edition uses
sudo apt install libretro-bsnes-mercury-performance
./build/sim/console_sim ~/Downloads/neonshore.sfc
```

Debian packages no Genesis core. Copy any libretro Genesis core into
`~/.config/retroarch/cores/` (RetroArch's own *Online Updater* puts them
there). For example: BlastEm (GPLv3), clownmdemu (AGPLv3), or Genesis Plus GX /
PicoDrive (free for non-commercial use only).

The core is chosen automatically. MadDeck searches `$MADDECK_CORES`, `./cores`,
`~/.config/retroarch/cores` and `/usr/lib/*/libretro` for these cores, in order:

| System | Core names searched |
|--------|---------------------|
| SNES | `bsnes_mercury_performance`, `bsnes_mercury_balanced`, `bsnes_mercury_accuracy`, `bsnes`, `snes9x` |
| Genesis | `blastem`, `clownmdemu`, `genesis_plus_gx`, `picodrive` |

Or pick one: `console_sim game.md --core /path/to/blastem_libretro.so`.
Battery saves go to `saves/<game>.sav` as with NES games. Pads map 1:1:
MadDeck's button bits are the RetroPad's SNES layout.

## One cart, every platform: Linux, Windows, RP2040

Every host runs carts on the same interpreter (wasm3 v0.5.0), with **one**
configuration and shared host code. So a `.cart` gives bit-for-bit the same
results everywhere: same draw calls, same pixels, same audio, same saves,
same traps. The rules are in `docs/cart_format.md` §4.

**Proof, not promise.** `cartcheck` (`tools/cartcheck/`) runs a cart headless
with scripted input and prints a digest of everything it did. CTest compares
that digest with `tests/conformance/` on each platform:

| Platform | How it's tested | vmtest | Hello Retro |
|---|---|:-:|:-:|
| Linux x86-64 | `ctest --test-dir build` | `415ed233` | `1bcc0d55` |
| Windows x86-64 | mingw-w64 cross build, run under Wine | `415ed233` | `1bcc0d55` |
| RP2040 CPU (Cortex-M0+) | bare-metal build, run under QEMU (unaligned accesses fault, as on the M0+) | `415ed233` | `1bcc0d55` |

`tests/vmtest` is a conformance cart. It covers 32/64-bit integer edge
cases, float rounding and conversions, unaligned loads and stores,
`memory.grow`, indirect calls, recursion, every `sys_v1` call, audio and a
final trap. The Cortex-M0+ run also measures the RP2040 stack and heap a cart
needs, and fails if the cart is over budget.

```sh
# Check your own cart (any platform):
./build/tools/cartcheck/cartcheck build/carts/my_game.cart --frames 600 --input "60:0080,90:0"

# RP2040 reference run (needs gcc-arm-none-eabi, libnewlib-arm-none-eabi, qemu-system-arm):
cmake -S . -B build-m0 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-cortex-m0plus-qemu.cmake
cmake --build build-m0 && ctest --test-dir build-m0
tools/cartcheck/qemu-run.sh build-m0/tools/cartcheck/cartcheck build/carts/my_game.cart
#   ... native stack used: 15780 bytes   <- must be <= 20480 to run on the console
#   ... wasm3 heap: 113976 bytes         <- must be <= 122880
```

### Windows build

Cross-compile from Debian/Ubuntu. Native MSYS2/MinGW works with the same CMake files.

```sh
sudo apt install mingw-w64 wine          # wine only to run the tests
tools/fetch_sdl2_mingw.sh                # official SDL2 2.32.10 for mingw, SHA-256 checked
cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-w64.cmake
cmake --build build-win && ctest --test-dir build-win
```

Copy `build-win/sim/console_sim.exe` and `SDL2.dll` to the Windows PC. Run
`console_sim.exe game.cart` or `console_sim.exe carts_folder`. SNES and
Genesis ROMs work with any libretro core `.dll` (searched in `cores\`,
`%APPDATA%\RetroArch\cores` and `C:\RetroArch-Win64\cores`).

## Simulator controls

| | Player 1 | Player 2 |
|-|----------|----------|
| D-pad | arrows | I J K L |
| B / A | Z / X | G / H |
| Y / X | A / S | T / Y |
| L / R | Q / W | R / U |
| Start / Select | Enter / Right Shift | B / V |

Gamepads map automatically, using SNES button positions. Esc quits, F11 toggles
fullscreen, F12 saves a screenshot. Hold Select+Start for one second to return
to the menu.

Options: `--scale N`, `--saves DIR`, `--quantize` (preview the RP2040's
RGB332 colours), `--mute`, `--core CORE.so`, `--autoboot`, `--seed N`, and for CI `--headless --frames N
--screenshot f.bmp --wav f.wav --input "60:0008,64:0"`.

On NES games, SNES **A** and **X** both act as NES A, and **B** and **Y** both
act as NES B.

## Writing a cart

```c
#include "cart_v1.h"
static const sys_v1_api_t *sys;
void cart_init(const sys_v1_api_t *s) { sys = s; }
void cart_update(void) {
    sys->clear(0x001F);
    if (sys->pad(0) & PAD_A) sys->rect_fill(150, 110, 20, 20, 0xFFE0);
    sys->flip();
}
```

```cmake
add_cart(my_game SOURCES main.c TITLE "My Game" AUTHOR "me")   # -> build/carts/my_game.cart
```

Constraints: C with no libc (freestanding), 64 KiB of total memory
(including the stack), and integer math preferred (the RP2040 has no FPU).
Keep functions moderate in size: on the RP2040, long inlined functions cost
native stack. Check with `cartcheck` and split them with
`__attribute__((noinline))`. See `docs/cart_format.md`.

## Status

* ✅ Simulator, packer, sample game: built and tested headless (video, audio, saves)
* ✅ NES: Neon Shore (`neonshore.nes`) plays in the simulator, including battery saves,
  and matches the reference core frame for frame
* ✅ SNES: Neon Shore (`neonshore.sfc`) plays in the simulator through bsnes-mercury, including saves
* ⚠ Genesis: the code path is the same libretro frontend, but not yet tested
  (no Genesis ROM or core was available)
* ✅ Carts run bit-identically on Linux, Windows (Wine) and the RP2040's CPU
  (QEMU). Checked by CTest on every platform.
* ✅ Firmware compiles and links to `maddeck.uf2`. Its RAM use is measured and
  checked at build time. A cart that crashes or hangs, or a freeze anywhere else, is caught
  (MPU stack guard, always-on watchdog, crash report on screen).
* ⚠ Firmware boot tested on real hardware (video). SD and USB-pad pins were
  corrected from the Waveshare schematic and still need a hardware re-test.
  See the checklist and RAM budget in `docs/hardware.md`. NES speed on the RP2040 is
  estimated, not measured. The UART prints `[nes]` frame timings, and the
  console skips drawing a frame when it falls behind.

Optional ROM tests (ROMs are never committed):
`cmake -B build -DMADDECK_TEST_NES_ROM=path/to/game.nes -DMADDECK_TEST_SNES_ROM=path/to/game.sfc && ctest --test-dir build`.

## Licenses

MadDeck is provided without warranty (see the disclaimer at the top).
Maddog Games is not responsible for any damage caused by flashing a board or
by using this code.

Third-party code keeps its own license: wasm3 (MIT), PicoDVI (BSD-3-Clause),
Pico SDK (BSD-3-Clause), no-OS-FatFS (Apache-2.0, FatFs BSD-style), and
libretro.h (MIT). The NES core in `host/nes/` is derived from Maddog Games'
Neon Shore native core. Libretro cores are installed separately and keep their
own licenses. Game ROMs are copyrighted by their publishers and are not part
of this repository.
MadDeck itself (firmware, simulator, SDK, tools and the hardware design) is
free software, released under the **GNU General Public License v3.0**. See
[`LICENSE`](LICENSE).
