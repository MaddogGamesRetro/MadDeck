# MadDeck `.cart` format and sys_v1 ABI (API version 1)

This document is normative. `spec/cart_v1.h` is the C view of the same contract.
Version 1 is **frozen**: hosts must keep running v1 carts unmodified, forever.

## 1. File layout

```
offset 0   cart_header_t (64 bytes, little-endian)
offset 64  code payload   (header.code_offset / code_size)
...        asset blob     (header.asset_offset / asset_size, optional)
```

| Offset | Size | Field          | Meaning |
|-------:|-----:|----------------|---------|
| 0      | 4    | `magic`        | ASCII `CART` |
| 4      | 2    | `api_version`  | `1` |
| 6      | 2    | `flags`        | bit 0 = WebAssembly payload (required in v1); other bits 0 |
| 8      | 24   | `title`        | UTF-8, NUL-padded (max 23 bytes + NUL) |
| 32     | 12   | `author`       | UTF-8, NUL-padded (max 11 bytes + NUL) |
| 44     | 4    | `code_offset`  | ≥ 64 |
| 48     | 4    | `code_size`    | > 0 |
| 52     | 4    | `asset_offset` | 0 when `asset_size` is 0 |
| 56     | 4    | `asset_size`   | may be 0 |
| 60     | 4    | `crc32`        | zlib CRC-32 of **every byte after the header** |

> The draft header in the original spec summed to 68 bytes (`author[16]`).
> `author` was shortened to 12 bytes so the header is the promised 64 bytes;
> a `_Static_assert` in `cart_v1.h` keeps it that way.

Hosts reject a cart whose magic, version, ranges or CRC don't check out.

The asset blob is reserved in v1: hosts check its range and CRC but don't
give it to the cart. Today, assets are compiled into the module's data segment.

## 2. Code payload: WebAssembly MVP

The payload is a WebAssembly 1.0 (MVP) binary. No post-MVP features are
allowed: build with `clang --target=wasm32 -mcpu=mvp`. This is what makes a
cart run unmodified on the RP2040 interpreter, on future RP2350 or ARM/x86
hosts, and on whatever exists 20 years from now.

Rules (enforced by `tools/pack_cart.py` and by every host):

* **Memory:** the module defines exactly one memory of exactly **1 page
  (64 KiB)**, with initial = maximum = 1. `memory.grow` always fails. (This
  is what fits next to a framebuffer in the RP2040's 264 KB.)
* **Imports:** functions from module `sys_v1` only (table below). No WASI,
  no memory/table/global imports.
* **Exports:** `cart_v1_init`, `cart_v1_update`; optionally
  `cart_v1_audio` + `cart_v1_audio_buf`. `sdk/cart_rt.c` provides all of these.

### 2.1 Imports (`sys_v1` module)

All values are i32. Pointers are offsets into the cart's linear memory. Hosts
bounds-check every pointer, and trap the cart if one is out of range.

| Import         | Signature                         | C API equivalent |
|----------------|-----------------------------------|------------------|
| `clear`        | `(rgb565)`                        | `sys->clear` |
| `pset`         | `(x, y, rgb565)`                  | `sys->pset` |
| `rect_fill`    | `(x, y, w, h, rgb565)`            | `sys->rect_fill` |
| `blit`         | `(ptr, x, y, w, h, key, flags)`   | `sys->blit`; `ptr` 2-byte aligned, `w*h` RGB565 values |
| `flip`         | `()`                              | `sys->flip` |
| `pad`          | `(player) -> bits`                | `sys->pad` |
| `audio_enable` | `(on)`                            | the cart's half of `sys->set_audio_callback` |
| `ticks_ms`     | `() -> ms`                        | `sys->ticks_ms` |
| `rand32`       | `() -> u32`                       | `sys->rand32` |
| `save_read`    | `(offset, ptr, len) -> n`         | `sys->save_read` |
| `save_write`   | `(offset, ptr, len) -> n`         | `sys->save_write` |

### 2.2 Exports

| Export              | Signature             | Called |
|---------------------|-----------------------|--------|
| `cart_v1_init`      | `()`                  | once, after loading |
| `cart_v1_update`    | `()`                  | 60 times per second |
| `cart_v1_audio`     | `(frames) -> frames`  | after `audio_enable(1)`, between updates; renders up to 1024 stereo frames |
| `cart_v1_audio_buf` | `() -> ptr`           | address of the interleaved int16 stereo buffer `cart_v1_audio` filled |

## 3. Runtime semantics

* **Frame loop.** The host calls `cart_v1_update()` once per 60 Hz tick, then
  presents the framebuffer. `flip()` marks the frame as done, but drawing
  never has to wait for it. Carts should still call it at the end of
  `cart_update` for API compatibility. The framebuffer persists between frames.
* **Colour.** Carts always pass RGB565. A host may show fewer colours: the
  RP2040 build uses an RGB332 framebuffer. Preview this with `console_sim --quantize`.
* **Audio.** 44.1 kHz stereo int16. The host calls the cart's audio callback
  on the same thread as `cart_update`, never at the same time. It asks for
  about 735 frames per tick (more or less, to correct clock drift).
* **Input.** `pad(i)` returns `cart_pad_button_t` bits for player 0 or 1, as
  of the start of the current tick. Holding SELECT+START for one second is
  reserved by the host for "return to menu".
* **Saves.** One 32 KiB slot per cart, stored at `/saves/<title>.sav`. Any
  character of the title other than `A-Z a-z 0-9 - _` becomes `_`. A read past
  the end of the file returns fewer bytes. Any access past 32 KiB returns -1.
* **Traps.** If a cart traps (bad memory access, unreachable, bad pointer
  passed to an import), the host stops it and shows an error screen.

## 4. Identical execution on every host

A `.cart` must behave the same on every host: the Linux and Windows
simulators, the RP2040 console and anything later. All hosts run it with
the same interpreter (wasm3 v0.5.0) under one configuration
(`cmake/maddeck.cmake`). Every host shares the same code for everything a
cart can observe (`host/`). These rules clarify v1; they don't change it:

* **Game time.** `ticks_ms()` is frame-locked: it returns
  `frames × 1000 / 60` since the cart started (integer division). A slow
  frame never makes a cart skip ahead. Two hosts fed the same inputs see the
  same times.
* **Random numbers.** `rand32()` is the same xorshift32 generator on every
  host (`host/sys_core.c`). The host picks the seed from its own entropy at
  cart start, so games differ from run to run. `console_sim --seed N` and
  `cartcheck --seed N` fix it for replays and tests.
* **Floating point.** IEEE 754 binary32/binary64, correctly rounded, with
  denormals, on every host. The RP2040 uses exact soft-float, not the ROM
  routines (those flush denormals). Wasm lets a CPU pick the bit pattern of a
  NaN result: that's the one difference a cart can observe. Integer maths is
  still preferred, since the RP2040 has no FPU.
* **Limits** (identical everywhere; exceeding one traps, or rejects the cart
  at load, the same way on every host):

  | Limit | Value |
  |---|---|
  | Linear memory | exactly 1 page (64 KiB), `memory.grow` returns -1 |
  | Wasm value stack | 8 KiB |
  | Nested Wasm calls | 64 (deeper traps with `[trap] stack overflow`) |
  | Operand stack height per function | 512 |
  | Save slot | 32 KiB, checked before the host's storage is touched |

  All functions are compiled when the cart loads, so a cart that a host would
  reject is rejected at load time, never mid-game.

* **RP2040 resources: the reference budget.** On a Cortex-M0+, wasm3 can't
  tail-call between instructions. A long straight run of Wasm code therefore
  costs about 32 bytes of native C stack per instruction until the next
  branch or return. Clang inlines every `static` function that's called once,
  so a big `cart_update` builds such runs. Each cart must fit:

  | Resource | Budget |
  |---|---|
  | Native C stack | 20 KiB (`MADDECK_NATIVE_STACK_BYTES`) |
  | wasm3 heap, incl. the 64 KiB memory | 120 KiB (`MADDECK_CART_HEAP_BYTES`) |

  `cartcheck` built for the Cortex-M0+ measures both exactly (see the
  README). If a cart is over budget, split long functions with
  `__attribute__((noinline))`. The console guards its stack with the MPU: a
  cart that overflows it is stopped and the menu reports the crash. It never
  corrupts memory. Hello Retro uses 15.8 KiB of stack and 114 KiB of heap.
