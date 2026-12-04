#ifndef MADDECK_AUDIO_I2S_H
#define MADDECK_AUDIO_I2S_H
#include "audio_ring.h"

/* Starts 44.1 kHz stereo I2S on PIO1, fed by DMA from `ring` (silence when
 * the ring runs dry). Call after the system clock is final. */
void audio_i2s_init(audio_ring_t *ring);

#endif
