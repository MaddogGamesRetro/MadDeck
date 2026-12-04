/* State for the MadDeck wasm3 patch (see cmake/maddeck.cmake): current and
 * deepest Wasm call nesting. vm_wasm.c resets both when a cart loads. */
#include <stdint.h>
uint32_t m3_maddeck_call_depth, m3_maddeck_call_depth_max;
