#include "nes_runner.h"
#include "gfx.h"
#include "nes/nes.h"

#define BORDER ((SCREEN_WIDTH - NES_W) / 2)   /* 32 px each side */
#define SAVE_DEBOUNCE_FRAMES 30               /* write 0.5 s after the game stops writing */

static const sys_v1_api_t *g_native;
static fb_pixel_t g_lut[64];
static int g_running, g_battery, g_save_timer;

static void line_cb(int y, const uint8_t *c) {
    fb_pixel_t *dst = gfx_framebuffer() + y * SCREEN_WIDTH + BORDER;
    for (int x = 0; x < NES_W; x++) dst[x] = g_lut[c[x] & 63];
}

static uint8_t to_nes_pad(uint16_t p) {
    uint8_t b = 0;
    if (p & (PAD_A | PAD_X)) b |= NES_A;     /* SNES X doubles as A */
    if (p & (PAD_B | PAD_Y)) b |= NES_B;     /* SNES Y doubles as B */
    if (p & PAD_SELECT) b |= NES_SELECT;
    if (p & PAD_START) b |= NES_START;
    if (p & PAD_UP) b |= NES_UP;
    if (p & PAD_DOWN) b |= NES_DOWN;
    if (p & PAD_LEFT) b |= NES_LEFT;
    if (p & PAD_RIGHT) b |= NES_RIGHT;
    return b;
}

static void flush_save(void) {
    if (g_battery) g_native->save_write(0, nes_sram(), (uint32_t)nes_sram_size());
}

const char *nesrun_start(const uint8_t *rom, uint32_t size, const sys_v1_api_t *native) {
    nesrun_stop();
    g_native = native;
    const char *err = nes_load(rom, size);
    if (err) { nes_unload(); return err; }
    for (int i = 0; i < 64; i++) {
        uint32_t c = nes_palette_rgb[i];
        g_lut[i] = fb_from565(RGB565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF));
    }
    nes_set_line_callback(line_cb);
    g_battery = nes_has_battery();
    if (g_battery) native->save_read(0, nes_sram(), (uint32_t)nes_sram_size());
    nes_reset();
    gfx_clear(0);
    g_save_timer = 0;
    g_running = 1;
    return NULL;
}

const int16_t *nesrun_frame(int skip_render) {
    nes_set_pads(to_nes_pad(g_native->pad(0)), to_nes_pad(g_native->pad(1)));
    nes_run_frame(skip_render);
    if (g_battery) {
        if (nes_sram_dirty()) g_save_timer = SAVE_DEBOUNCE_FRAMES;
        else if (g_save_timer && --g_save_timer == 0) flush_save();
    }
    return nes_audio();
}

void nesrun_stop(void) {
    if (!g_running) return;
    if (g_save_timer) flush_save();
    nes_unload();
    g_running = 0;
}
