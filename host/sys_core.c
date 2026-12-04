#include "sys_core.h"
#include "cart_v1.h"

static uint32_t g_frames;
static uint32_t g_rng;

void sys_core_start(uint32_t seed) {
    g_frames = 0;
    /* splitmix32-style scramble so nearby seeds give unrelated sequences */
    seed += 0x9E3779B9u;
    seed = (seed ^ (seed >> 16)) * 0x85EBCA6Bu;
    seed = (seed ^ (seed >> 13)) * 0xC2B2AE35u;
    seed ^= seed >> 16;
    g_rng = seed ? seed : 0x6D2B79F5u;   /* xorshift must not start at 0 */
}

void sys_core_frame_done(void) { g_frames++; }

uint32_t sys_core_frames(void) { return g_frames; }

uint32_t sys_core_ticks_ms(void) {
    return (uint32_t)(((uint64_t)g_frames * 1000u) / TARGET_FPS);
}

uint32_t sys_core_rand32(void) {
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return g_rng = x;
}
