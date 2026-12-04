/* sys_core.h - the parts of sys_v1 every host must implement identically.
 *
 * A .cart must behave the same on Linux, Windows, the RP2040 and any future
 * host. Drawing, saves and audio already go through shared code (gfx.c,
 * vm_wasm.c); this file covers the two remaining calls whose obvious
 * implementations differ between platforms:
 *
 *   ticks_ms: game time, not wall-clock time. It advances exactly 1000/60 ms
 *             per frame, so a slow frame never makes a cart skip ahead, and a
 *             replay of the same inputs gives the same result on every host.
 *   rand32:   one generator (xorshift32) on every host. The host seeds it from
 *             its own entropy at cart start, or with a fixed seed for replays
 *             and conformance tests.
 */
#ifndef HOST_SYS_CORE_H
#define HOST_SYS_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void     sys_core_start(uint32_t seed);   /* call when a cart starts */
void     sys_core_frame_done(void);       /* call after every cart_update */
uint32_t sys_core_frames(void);
uint32_t sys_core_ticks_ms(void);
uint32_t sys_core_rand32(void);

#ifdef __cplusplus
}
#endif
#endif
