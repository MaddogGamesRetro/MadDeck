/* vm_wasm.h - runs a WebAssembly cart (wasm3) on top of a platform's native
 * sys_v1_api_t. Identical on the simulator and on the RP2040 firmware. */
#ifndef HOST_VM_WASM_H
#define HOST_VM_WASM_H

#include <stdint.h>
#include "cart_v1.h"

#ifdef __cplusplus
extern "C" {
#endif

/* `code` must stay valid until vm_unload(). `native` is the platform's own
 * implementation of the frozen API. Each call returns NULL on success, or an
 * error/trap message (the cart should then be stopped with vm_unload()). */
const char *vm_load(const uint8_t *code, uint32_t size, const sys_v1_api_t *native);
const char *vm_init(void);    /* runs the cart's cart_init() */
const char *vm_update(void);  /* runs one cart_update() */
const char *vm_last_error(void); /* sticky trap from the audio path, or NULL */
int         vm_flip_requested(void); /* did the cart call flip() this tick? (clears) */
void        vm_unload(void);
/* Conformance tracing: when crc is non-NULL, every sys_v1 call the cart makes
 * (arguments, results, pixel/save/audio data) is folded into *crc (CRC32). */
void        vm_set_trace(uint32_t *crc);
/* Deepest Wasm call nesting since vm_load (limit: d_m3MaxCallDepth). */
uint32_t    vm_max_call_depth(void);

#ifdef __cplusplus
}
#endif
#endif
