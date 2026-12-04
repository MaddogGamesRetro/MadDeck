/* nes_runner.h - runs an iNES ROM as a console "cart": draws into the
 * console framebuffer (256x240 centred in 320x240), maps the pads, and keeps
 * battery saves in the console's save slot. Shared by sim and firmware. */
#ifndef HOST_NES_RUNNER_H
#define HOST_NES_RUNNER_H

#include <stdint.h>
#include "cart_v1.h"

#ifdef __cplusplus
extern "C" {
#endif

/* `rom` must stay valid until nesrun_stop(). Saves go through native->save_*. */
const char    *nesrun_start(const uint8_t *rom, uint32_t size, const sys_v1_api_t *native);
/* One 60 Hz frame. Returns AUDIO_FRAMES_PER_TICK stereo frames to play. */
const int16_t *nesrun_frame(int skip_render);
void           nesrun_stop(void);   /* flushes the battery save */

#ifdef __cplusplus
}
#endif
#endif
