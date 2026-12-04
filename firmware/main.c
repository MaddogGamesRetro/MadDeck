/* MadDeck firmware for the Waveshare RP2040-PiZero.
 *
 * Core 0: boot menu, Wasm cart interpreter (wasm3), controllers, audio pump.
 * Core 1: PicoDVI TMDS encoding. Audio leaves via PIO1 + DMA to a PCM5102A.
 * Every hardware call is behind the sys_v1_api_t below - carts never see it.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/rand.h"
#include "pico/stdlib.h"

#include "audio_i2s.h"
#include "audio_ring.h"
#include "cart_format.h"
#include "cart_v1.h"
#include "gfx.h"
#include "menu.h"
#include "nes_runner.h"
#include "pads.h"
#include "storage.h"
#include "video.h"
#include "vm_wasm.h"

extern const uint8_t maddeck_builtin_cart[];
extern const uint8_t maddeck_builtin_cart_end[];
#define BUILTIN_PATH "builtin:"

static uint32_t        ring_buf[2048];
static audio_ring_t    ring;
static cart_audio_cb_t audio_cb;
static uint32_t        cart_start_ms;

/* ------------------------------------------------- native sys_v1 (RP2040) */

static void     n_clear(uint16_t c) { gfx_clear(c); }
static void     n_pset(int16_t x, int16_t y, uint16_t c) { gfx_pset(x, y, c); }
static void     n_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) { gfx_rect_fill(x, y, w, h, c); }
static void     n_blit(const uint16_t *p, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t k, uint8_t f)
                { gfx_blit(p, x, y, w, h, k, f); }
static void     n_flip(void) { }
static uint16_t n_pad(uint8_t i) { return pads_get(i); }
static void     n_set_audio_cb(cart_audio_cb_t cb) { audio_cb = cb; }
static uint32_t n_ticks(void) { return to_ms_since_boot(get_absolute_time()) - cart_start_ms; }
static uint32_t n_rand(void) { return get_rand_32(); }

static const sys_v1_api_t native = {
    n_clear, n_pset, n_rect, n_blit, n_flip, n_pad, n_set_audio_cb,
    n_ticks, n_rand, storage_save_read, storage_save_write,
};

/* ------------------------------------------------------------ carts ----- */

static uint8_t *cart_ram; /* code buffer for SD carts (builtin runs from flash) */

/* RAM is the RP2040's tightest resource: log the margin over UART. wasm3
 * compiles functions lazily, so usage grows a little during the first frames. */
static void report_heap(const char *when) {
    extern char __StackLimit, __bss_end__;
    struct mallinfo mi = mallinfo();
    uint32_t total = (uint32_t)(&__StackLimit - &__bss_end__);
    printf("[heap] %s: %u used / %u total (%u free)\n", when, (unsigned)mi.uordblks,
           (unsigned)total, (unsigned)(total - mi.uordblks));
}

static int is_nes;          /* running an NES ROM (from the flash slot) */

static void cart_stop(void) {
    if (is_nes) nesrun_stop();
    is_nes = 0;
    vm_unload();
    audio_cb = NULL;
    free(cart_ram);
    cart_ram = NULL;
}

static const char *cart_start(const char *path) {
    cart_stop();
    cart_header_t h;
    const uint8_t *code;
    const char *err = NULL;
    int kind = rom_kind(path);
    if (kind == ROM_SNES || kind == ROM_GENESIS)
        return kind == ROM_SNES ? "SNES NEEDS THE LINUX/PC BUILD" : "GENESIS NEEDS THE LINUX/PC BUILD";
    if (kind == ROM_NES) {
        menu_draw_message("LOADING", path, "COPYING ROM TO FLASH...");
        uint32_t size = 0;
        const uint8_t *rom = storage_load_rom_to_flash(path, &size, &err);
        if (!rom) return err;
        char save_name[64];
        save_name_from_path(path, save_name, sizeof save_name);
        storage_set_save_name(save_name);
        cart_start_ms = to_ms_since_boot(get_absolute_time());
        if ((err = nesrun_start(rom, size, &native))) return err;
        is_nes = 1;
        report_heap("NES ROM started");
        return NULL;
    }
    if (!strcmp(path, BUILTIN_PATH)) {
        uint32_t size = (uint32_t)(maddeck_builtin_cart_end - maddeck_builtin_cart);
        memcpy(&h, maddeck_builtin_cart, sizeof h);
        if ((err = cart_header_check(&h, size))) return err;
        code = maddeck_builtin_cart + h.code_offset; /* executes straight from XIP flash */
    } else {
        menu_draw_message("LOADING", path, NULL);
        if (!(cart_ram = storage_load_cart(path, &h, &err))) return err;
        code = cart_ram;
    }
    char save_name[48];
    cart_save_name(&h, save_name, sizeof save_name);
    storage_set_save_name(save_name);
    cart_start_ms = to_ms_since_boot(get_absolute_time());
    if ((err = vm_load(code, h.code_size, &native))) return err;
    err = vm_init();
    report_heap("cart started");
    return err;
}

/* Rebuild the game list. With autoboot set (power-on, card just inserted)
 * the last game played - or the first game on the card - starts after a 3 s
 * countdown, like switching on a console with a cartridge in it. */
static void build_menu(menu_t *m, bool sd_ok, bool autoboot) {
    menu_reset(m);
    const cart_header_t *h = (const cart_header_t *)maddeck_builtin_cart;
    menu_entry_t *e = &m->entries[m->count++];
    cart_field_str(e->title, sizeof e->title, h->title, sizeof h->title);
    cart_field_str(e->author, sizeof e->author, "BUILT-IN", 8);
    strcpy(e->path, BUILTIN_PATH);
    if (!sd_ok) { m->status = "NO SD CARD - INSERT ONE TO PLAY"; return; }
    storage_scan_carts(m);
    menu_sort(m, 1);
    if (autoboot) {
        char last[100];
        storage_get_last_game(last, sizeof last);
        int pick = menu_arm_autoboot(m, last, 1);   /* 1: skip the built-in game */
        if (pick >= 0) printf("autoboot: %s\n", m->entries[pick].path);
    }
}

/* ------------------------------------------------------------- main ----- */

enum { MODE_MENU, MODE_GAME, MODE_ERROR };

int main(void) {
    video_init();          /* sets clk_sys = 252 MHz first */
    stdio_init_all();      /* UART0 debug on GP0/GP1 */
    pads_init();
    audio_ring_init(&ring, ring_buf, 2048);
    audio_i2s_init(&ring);

    printf("MadDeck firmware, sys_v1 API %d\n", CART_API_VERSION);
    menu_draw_message("MADDECK", "MOUNTING SD CARD...", NULL);
    bool sd_ok = storage_mount();
    printf("SD %s\n", sd_ok ? "mounted" : "not found");
    report_heap("boot");

    static menu_t menu;
    build_menu(&menu, sd_ok, true);
    uint32_t sd_retry = 0;

    static int16_t scratch[1024 * 2];
    int mode = MODE_MENU, combo = 0;
    const char *error = NULL;
    uint16_t prev = 0;

    for (;;) {
        video_wait_vsync();
        pads_poll();
        uint16_t p1 = pads_get(0);

        switch (mode) {
        case MODE_MENU: {
            /* hot-plug: no card yet? try again every 2 s, then autoboot it */
            if (!sd_ok && ++sd_retry >= 2 * TARGET_FPS) {
                sd_retry = 0;
                if ((sd_ok = storage_mount())) {
                    printf("SD inserted\n");
                    build_menu(&menu, sd_ok, true);
                }
            }
            int pick = menu_frame(&menu, p1);
            if (pick >= 0) {
                const char *path = menu.entries[pick].path;
                error = cart_start(path);
                if (!error && strcmp(path, BUILTIN_PATH)) storage_set_last_game(path);
                mode = error ? MODE_ERROR : MODE_GAME;
                if (error) { printf("cart error: %s\n", error); cart_stop(); }
                combo = 0;
            }
            break;
        }
        case MODE_GAME:
            if (is_nes) {
                /* Auto frame skip: if the last frame ran long, emulate the next
                 * one without drawing so the game and its music keep 60 Hz. */
                static uint32_t last_us, slow_frames, frames;
                uint32_t t0 = time_us_32();
                const int16_t *pcm = nesrun_frame(last_us > 14000);
                audio_ring_push(&ring, pcm, AUDIO_FRAMES_PER_TICK);
                last_us = time_us_32() - t0;
                if (last_us > 16000) slow_frames++;
                if (++frames == 300) {
                    printf("[nes] last frame %u us, %u of 300 frames over budget\n",
                           (unsigned)last_us, (unsigned)slow_frames);
                    frames = slow_frames = 0;
                }
            } else if ((error = vm_update()) == NULL) {
                vm_flip_requested();
                audio_ring_pump(&ring, audio_cb, scratch, 1024);
                error = vm_last_error();
            }
            if (error) { printf("cart trap: %s\n", error); cart_stop(); mode = MODE_ERROR; break; }
            combo = ((p1 & (PAD_SELECT | PAD_START)) == (PAD_SELECT | PAD_START)) ? combo + 1 : 0;
            if (combo >= TARGET_FPS) {
                cart_stop();
                if (!sd_ok) sd_ok = storage_mount(); /* card may have been inserted */
                build_menu(&menu, sd_ok, false);
                mode = MODE_MENU;
            }
            break;
        case MODE_ERROR:
            menu_draw_message("CART ERROR", error, "PRESS START FOR MENU");
            if ((p1 & ~prev) & PAD_START) {
                if (!sd_ok) sd_ok = storage_mount();
                build_menu(&menu, sd_ok, false);
                mode = MODE_MENU;
            }
            break;
        }
        prev = p1;
    }
}
