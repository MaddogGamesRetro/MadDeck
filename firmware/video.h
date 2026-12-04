#ifndef MADDECK_VIDEO_H
#define MADDECK_VIDEO_H
#include <stdint.h>

/* Brings up 640x480p60 DVI (320x240 doubled) on core 1 and binds the RGB332
 * framebuffer to host/gfx.c. Also sets clk_sys to 252 MHz. */
void     video_init(void);
/* Blocks until the next vertical blank (60 Hz). */
void     video_wait_vsync(void);
uint32_t video_frame_count(void);

#endif
