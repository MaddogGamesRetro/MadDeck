/* gfx.h - 320x240 software rasterizer shared by the simulator and firmware.
 *
 * Carts always speak RGB565. The framebuffer format is a host choice:
 *   CONSOLE_FB_BPP=16  RGB565 (simulator, RP2350)
 *   CONSOLE_FB_BPP=8   RGB332 (RP2040: a 16bpp frame would eat 150 of 264 KB)
 */
#ifndef HOST_GFX_H
#define HOST_GFX_H

#include <stdint.h>
#include "cart_v1.h"

#ifndef CONSOLE_FB_BPP
#define CONSOLE_FB_BPP 16
#endif

#if CONSOLE_FB_BPP == 8
typedef uint8_t fb_pixel_t;
static inline fb_pixel_t fb_from565(uint16_t c) {
    return (fb_pixel_t)(((c >> 8) & 0xE0) | ((c >> 6) & 0x1C) | ((c >> 3) & 0x03));
}
#elif CONSOLE_FB_BPP == 16
typedef uint16_t fb_pixel_t;
static inline fb_pixel_t fb_from565(uint16_t c) { return c; }
#else
#error "CONSOLE_FB_BPP must be 8 or 16"
#endif

#ifdef __cplusplus
extern "C" {
#endif

void gfx_bind(fb_pixel_t *fb);   /* SCREEN_WIDTH*SCREEN_HEIGHT pixels */
fb_pixel_t *gfx_framebuffer(void);

void gfx_clear(uint16_t c);
void gfx_pset(int x, int y, uint16_t c);
void gfx_rect_fill(int x, int y, int w, int h, uint16_t c);
/* pixels must be 2-byte aligned host memory holding w*h RGB565 values. */
void gfx_blit(const uint16_t *pixels, int x, int y, int w, int h, uint16_t key, uint8_t flags);
/* 5x7 font, `scale` >= 1, 6*scale px advance. Returns x after the text. */
int  gfx_text(int x, int y, const char *s, uint16_t c, int scale);

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

#ifdef __cplusplus
}
#endif
#endif
