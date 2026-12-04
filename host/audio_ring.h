/* audio_ring.h - lock-free single-producer/single-consumer ring of stereo
 * frames (int16 L in low half, R in high half - the I2S PIO word layout).
 * Producer: main loop (game audio callback). Consumer: audio thread/IRQ. */
#ifndef HOST_AUDIO_RING_H
#define HOST_AUDIO_RING_H

#include <stdint.h>
#include <stddef.h>
#include "cart_v1.h"

typedef struct {
    uint32_t *buf;
    uint32_t mask;              /* capacity - 1, capacity is a power of two */
    volatile uint32_t head;     /* written by producer */
    volatile uint32_t tail;     /* written by consumer */
} audio_ring_t;

static inline void audio_ring_init(audio_ring_t *r, uint32_t *buf, uint32_t capacity_pow2) {
    r->buf = buf; r->mask = capacity_pow2 - 1; r->head = r->tail = 0;
}
static inline uint32_t audio_ring_count(const audio_ring_t *r) { return r->head - r->tail; }
static inline uint32_t audio_ring_space(const audio_ring_t *r) { return r->mask + 1 - audio_ring_count(r); }

static inline void audio_ring_push(audio_ring_t *r, const int16_t *stereo, uint32_t frames) {
    uint32_t space = audio_ring_space(r);
    if (frames > space) frames = space;
    uint32_t h = r->head;
    for (uint32_t i = 0; i < frames; i++)
        r->buf[(h + i) & r->mask] = (uint16_t)stereo[2 * i] | ((uint32_t)(uint16_t)stereo[2 * i + 1] << 16);
    __sync_synchronize();
    r->head = h + frames;
}

/* Pops up to `frames` packed frames; pads the rest with silence. Returns frames popped. */
static inline uint32_t audio_ring_pop(audio_ring_t *r, uint32_t *out, uint32_t frames) {
    uint32_t n = audio_ring_count(r);
    if (n > frames) n = frames;
    uint32_t t = r->tail;
    for (uint32_t i = 0; i < n; i++) out[i] = r->buf[(t + i) & r->mask];
    for (uint32_t i = n; i < frames; i++) out[i] = 0;
    __sync_synchronize();
    r->tail = t + n;
    return n;
}

/* Called once per 60 Hz tick from the main loop: asks the game's callback for
 * ~735 frames, nudging the amount to keep the ring between 2 and 4 ticks full
 * so host clock drift never causes underruns or unbounded latency. */
static inline void audio_ring_pump(audio_ring_t *r, cart_audio_cb_t cb, int16_t *scratch, uint32_t scratch_frames) {
    if (!cb) return;
    uint32_t fill = audio_ring_count(r), want = AUDIO_FRAMES_PER_TICK;
    if (fill < 2 * AUDIO_FRAMES_PER_TICK) want += AUDIO_FRAMES_PER_TICK / 4;
    else if (fill > 4 * AUDIO_FRAMES_PER_TICK) want -= AUDIO_FRAMES_PER_TICK / 4;
    while (want) {
        uint32_t n = want > scratch_frames ? scratch_frames : want;
        if (n > audio_ring_space(r)) n = audio_ring_space(r);
        if (!n) break;
        cb(scratch, n);
        audio_ring_push(r, scratch, n);
        want -= n;
    }
}

#endif
