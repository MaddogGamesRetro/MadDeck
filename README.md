# MadDeck: an open-source retro console

A tiny, fully open game console built on a **Waveshare RP2040-PiZero**. It has
HDMI video at 320×240 and 60 Hz, 44.1 kHz stereo I2S audio, two SNES/NES
controller ports, and games ("carts") on a microSD card.

Carts are **WebAssembly MVP** modules that use a frozen, 11-function C API
(`spec/cart_v1.h`). A cart never touches hardware, so the same `.cart` file
runs on the desktop simulator today, on the RP2040 tonight, and on whatever
hardware comes later.

```
spec/        cart_v1.h: the frozen v1 API + 64-byte .cart header
sdk/         cart_rt.c (guest runtime), cart.cmake (add_cart), font5x7.h
host/        portable console core shared by sim + firmware:
             cart validation, rasterizer, boot menu, wasm3 bridge, audio ring
sim/         SDL2 desktop simulator (console_sim)
firmware/    RP2040-PiZero firmware: PicoDVI, I2S DAC, SNES pads, FatFs
examples/    hello_retro: arcade shooter, 2P co-op, chiptune, high-score save
tools/       pack_cart.py (pack/inspect .cart), gen_font.py
docs/        cart_format.md (normative ABI), hardware.md (BOM, wiring, bring-up)
third_party/ wasm3 v0.5.0, PicoDVI, pico-sdk, no-OS-FatFS (git submodules)
```

## Quick start (Debian/Ubuntu)

```sh
sudo apt install cmake ninja-build libsdl2-dev clang lld python3 \
                 gcc-arm-none-eabi libnewlib-arm-none-eabi
git submodule update --init third_party/wasm3 third_party/PicoDVI \
                            third_party/fatfs_sd third_party/pico-sdk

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
with no SD card. For more games, copy `.cart` files to `/carts/` on a FAT32 card.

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
RGB332 colours), `--mute`, and for CI `--headless --frames N --screenshot f.bmp
--wav f.wav --input "60:0008,64:0"`.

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
See `docs/cart_format.md`.

## Status

* ✅ Simulator, packer, sample game: built and tested headless (video, audio, saves)
* ✅ Firmware compiles and links to `maddeck.uf2`
* ⚠ Firmware **not yet run on real hardware**. See the checklist and RAM
  budget in `docs/hardware.md`. The SD pins and header pin numbers need to be
  checked against the Waveshare schematic.

## Licenses

Third-party code keeps its own license: wasm3 (MIT), PicoDVI (BSD-3-Clause),
Pico SDK (BSD-3-Clause), and no-OS-FatFS (Apache-2.0, FatFs BSD-style).
`LICENSE` (CERN-OHL-P v2) covers the hardware design.
