#include "gfx.h"
#include "font5x7.h"

static fb_pixel_t *g_fb;

void gfx_bind(fb_pixel_t *fb) { g_fb = fb; }
fb_pixel_t *gfx_framebuffer(void) { return g_fb; }

void gfx_clear(uint16_t c) {
    fb_pixel_t p = fb_from565(c);
    fb_pixel_t *d = g_fb;
    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; i++) d[i] = p;
}

void gfx_pset(int x, int y, uint16_t c) {
    if ((unsigned)x < SCREEN_WIDTH && (unsigned)y < SCREEN_HEIGHT)
        g_fb[y * SCREEN_WIDTH + x] = fb_from565(c);
}

void gfx_rect_fill(int x, int y, int w, int h, uint16_t c) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_WIDTH ? SCREEN_WIDTH : x + w;
    int y1 = y + h > SCREEN_HEIGHT ? SCREEN_HEIGHT : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    fb_pixel_t p = fb_from565(c);
    for (int yy = y0; yy < y1; yy++) {
        fb_pixel_t *row = g_fb + yy * SCREEN_WIDTH;
        for (int xx = x0; xx < x1; xx++) row[xx] = p;
    }
}

void gfx_blit(const uint16_t *px, int x, int y, int w, int h, uint16_t key, uint8_t flags) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? -x : 0, y0 = y < 0 ? -y : 0;
    int x1 = x + w > SCREEN_WIDTH ? SCREEN_WIDTH - x : w;
    int y1 = y + h > SCREEN_HEIGHT ? SCREEN_HEIGHT - y : h;
    for (int sy = y0; sy < y1; sy++) {
        int srow = (flags & BLIT_FLIP_V) ? (h - 1 - sy) : sy;
        const uint16_t *src = px + srow * w;
        fb_pixel_t *dst = g_fb + (y + sy) * SCREEN_WIDTH + x;
        if (flags & BLIT_FLIP_H) {
            for (int sx = x0; sx < x1; sx++) {
                uint16_t c = src[w - 1 - sx];
                if (c != key) dst[sx] = fb_from565(c);
            }
        } else {
            for (int sx = x0; sx < x1; sx++) {
                uint16_t c = src[sx];
                if (c != key) dst[sx] = fb_from565(c);
            }
        }
    }
}

int gfx_text(int x, int y, const char *s, uint16_t c, int scale) {
    if (scale < 1) scale = 1;
    for (; *s; s++) {
        const uint8_t *g = font5x7_glyph(*s);
        for (int r = 0; r < 7; r++)
            for (int col = 0; col < 5; col++)
                if (g[r] & (0x10 >> col))
                    gfx_rect_fill(x + col * scale, y + r * scale, scale, scale, c);
        x += 6 * scale;
    }
    return x;
}
