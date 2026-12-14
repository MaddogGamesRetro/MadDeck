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

#include "hardware/structs/mpu.h"
#include "hardware/watchdog.h"
#include "pico/rand.h"
#include "pico/stdlib.h"

#include "audio_i2s.h"
#include "audio_ring.h"
#include "maddeck_crash.h"
#include "cart_format.h"
#include "cart_v1.h"
#include "gfx.h"
#include "menu.h"
#include "nes_runner.h"
#include "pads.h"
#include "storage.h"
#include "sys_core.h"
#include "video.h"
#include "vm_wasm.h"

extern const uint8_t maddeck_builtin_cart[];
extern const uint8_t maddeck_builtin_cart_end[];
#define BUILTIN_PATH "builtin:"

static uint32_t        ring_buf[2048];
static audio_ring_t    ring;
static cart_audio_cb_t audio_cb;

/* ------------------------------------------------- native sys_v1 (RP2040) */

static void     n_clear(uint16_t c) { gfx_clear(c); }
static void     n_pset(int16_t x, int16_t y, uint16_t c) { gfx_pset(x, y, c); }
static void     n_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) { gfx_rect_fill(x, y, w, h, c); }
static void     n_blit(const uint16_t *p, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t k, uint8_t f)
                { gfx_blit(p, x, y, w, h, k, f); }
static void     n_flip(void) { }
static uint16_t n_pad(uint8_t i) { return pads_get(i); }
static void     n_set_audio_cb(cart_audio_cb_t cb) { audio_cb = cb; }
/* game time + RNG: host/sys_core.c, identical on every host */
static uint32_t n_ticks(void) { return sys_core_ticks_ms(); }
static uint32_t n_rand(void) { return sys_core_rand32(); }

static const sys_v1_api_t native = {
    n_clear, n_pset, n_rect, n_blit, n_flip, n_pad, n_set_audio_cb,
    n_ticks, n_rand, storage_save_read, storage_save_write,
};

/* ------------------------------------------------------------ carts ----- */

/* ---- RAM: the RP2040's tightest resource --------------------------------
 * The main loop (and so every cart) runs on its own stack: wasm3 can't
 * tail-call on a Cortex-M0+, so a cart needs several KB of native stack
 * (tools/cartcheck measures it; the budget is MADDECK_NATIVE_STACK_BYTES).
 * An MPU region below it makes an overflow fault instead of corrupting
 * memory; the watchdog then reboots and the menu reports the crash. */
#define STACK_GUARD_BYTES 1024
static uint8_t main_stack[STACK_GUARD_BYTES + MADDECK_NATIVE_STACK_BYTES]
    __attribute__((aligned(STACK_GUARD_BYTES), section(".maddeck_stack")));   /* first in RAM: linker/ */

static void stack_guard_init(void) {
    mpu_hw->ctrl = 0;
    mpu_hw->rnr = 7;
    mpu_hw->rbar = (uint32_t)(uintptr_t)main_stack;   /* 1 KB aligned */
    mpu_hw->rasr = (1u << 28)          /* XN */
                 | (0u << 24)          /* AP: no access */
                 | (9u << 1)           /* SIZE: 2^(9+1) = 1 KB */
                 | 1u;                 /* ENABLE */
    mpu_hw->ctrl = M0PLUS_MPU_CTRL_PRIVDEFENA_BITS | M0PLUS_MPU_CTRL_ENABLE_BITS;
    __asm volatile("dsb\n\tisb" ::: "memory");
}

static uint32_t stack_used(void) {   /* high-water mark (stack painted at boot) */
    const uint32_t *p = (const uint32_t *)(main_stack + STACK_GUARD_BYTES);
    const uint32_t *top = (const uint32_t *)(main_stack + sizeof main_stack);
    while (p < top && *p == 0xC0DEC0DEu) p++;
    return (uint32_t)((const uint8_t *)top - (const uint8_t *)p);
}

/* Crash detection: set while a game runs; survives a watchdog reboot.
 * (Scratch 0-3 belong to the app; the SDK and boot ROM use 4-7.) The
 * watchdog itself runs all the time, see maddeck_crash.c. */
#define CRASH_MAGIC  0x4D444352u   /* "MDCR" */
#define CRASH_SCRATCH 1

static void game_guard(bool on) {
    watchdog_hw->scratch[CRASH_SCRATCH] = on ? CRASH_MAGIC : 0;
}

static void report_heap(const char *when) {
    extern char __StackLimit, __bss_end__;
    struct mallinfo mi = mallinfo();
    uint32_t total = (uint32_t)(&__StackLimit - &__bss_end__);
    printf("[heap] %s: %u used / %u total (%u free); stack %u / %u; core1 stack %u / %u\n", when,
           (unsigned)mi.uordblks, (unsigned)total, (unsigned)(total - mi.uordblks), (unsigned)stack_used(),
           (unsigned)MADDECK_NATIVE_STACK_BYTES, (unsigned)video_core1_stack_used(),
           (unsigned)video_core1_stack_size());
}

static int is_nes;          /* running an NES ROM (from the flash slot) */

static void cart_stop(void) {
    game_guard(false);
    if (is_nes) nesrun_stop();
    is_nes = 0;
    vm_unload();
    audio_cb = NULL;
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
        game_guard(true);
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
        if (!(code = storage_load_cart(path, &h, &err))) return err;   /* runs from flash */
    }
    char save_name[48];
    cart_save_name(&h, save_name, sizeof save_name);
    storage_set_save_name(save_name);
    sys_core_start(get_rand_32());   /* seeded from the RP2040's hardware entropy */
    game_guard(true);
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
    if (!sd_ok) { m->status = storage_mount_error(); return; }
    if (!storage_scan_carts(m)) m->status = "NO GAMES ON THE SD CARD (.NES .CART)";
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

/* The game list lives on the heap only while the menu shows: a running cart
 * gets that RAM back (the list is rebuilt from the card on return). */
static menu_t *menu;
static bool    sd_ok;

static void menu_open(bool autoboot) {
    if (!menu) menu = malloc(sizeof *menu);
    if (!menu) { printf("menu: out of memory\n"); return; }
    build_menu(menu, sd_ok, autoboot);
}

static void menu_close(void) { free(menu); menu = NULL; }

static void __attribute__((noreturn, noinline, used)) main_loop(void) {
    menu_draw_message("MADDECK", "MOUNTING SD CARD...", NULL);
    sd_ok = storage_mount();
    printf("SD %s\n", sd_ok ? "mounted" : "not found");

    int mode = MODE_MENU, combo = 0;
    const char *error = NULL, *error_title = "CART ERROR";
    static char crash1[64], crash2[64];
    uint16_t prev = 0;
    uint32_t sd_retry = 0, error_frames = 0;

    /* Did the last run fail (a game crashed, a panic, a hard fault, or
     * something hung and the watchdog restarted us)? Then don't autoboot
     * into the same failure again - say what happened instead. */
    bool game_crashed = watchdog_caused_reboot() && watchdog_hw->scratch[CRASH_SCRATCH] == CRASH_MAGIC;
    watchdog_hw->scratch[CRASH_SCRATCH] = 0;
    if (crash_last(crash1, crash2, sizeof crash1)) {
        error_title = "RESTARTED AFTER AN ERROR";
        error = crash1;
        mode = MODE_ERROR;
    } else if (game_crashed) {
        printf("previous game crashed (stack overflow or hang)\n");
        error = "THE GAME CRASHED (OUT OF STACK OR FROZE)";
        mode = MODE_ERROR;
    } else {
        menu_open(true);
    }
    report_heap("boot");

    /* audio scratch: 256 frames per callback chunk, off main RAM (scratch Y:
     * scratch X holds core 1's 2 KB stack and the USB buffers) */
    static int16_t __scratch_y("maddeck_audio") scratch[256 * 2];

    for (;;) {
        watchdog_update();
        video_wait_vsync();
        pads_poll();
        crash_activity(mode == MODE_GAME ? ACT_GAME : ACT_MENU);
        uint16_t p1 = pads_get(0);

        switch (mode) {
        case MODE_MENU: {
            if (!menu) { menu_open(false); if (!menu) break; }
            /* hot-plug: no card yet? try again every 2 s, then autoboot it */
            if (!sd_ok && ++sd_retry >= 2 * TARGET_FPS) {
                sd_retry = 0;
                if ((sd_ok = storage_mount())) {
                    printf("SD inserted\n");
                    menu_open(true);
                }
            }
            int pick = menu_frame(menu, p1);
            if (pick >= 0) {
                char path[sizeof menu->entries[0].path];
                memcpy(path, menu->entries[pick].path, sizeof path);
                menu_close();                    /* give the cart the RAM */
                error = cart_start(path);
                error_title = "CART ERROR";
                error_frames = 0;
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
                sys_core_frame_done();
                audio_ring_pump(&ring, audio_cb, scratch, 256);
                error = vm_last_error();
            }
            if (error) {
                printf("cart trap: %s\n", error);
                cart_stop();
                error_title = "CART ERROR";
                error_frames = 0;
                mode = MODE_ERROR;
                break;
            }
            combo = ((p1 & (PAD_SELECT | PAD_START)) == (PAD_SELECT | PAD_START)) ? combo + 1 : 0;
            if (combo >= TARGET_FPS) {
                cart_stop();
                if (!sd_ok) sd_ok = storage_mount(); /* card may have been inserted */
                menu_open(false);
                mode = MODE_MENU;
            }
            break;
        case MODE_ERROR:
            /* START, or 15 s, returns to the menu - without autobooting, so a
             * game that fails every time can't trap the console in a loop. */
            menu_draw_message(error_title, error, error == crash1 ? crash2 : "PRESS START FOR MENU");
            if (error == crash1) gfx_text(16, 120, "PRESS START FOR MENU", 0xFFFF, 1);
            if (((p1 & ~prev) & PAD_START) || ++error_frames >= 15 * TARGET_FPS) {
                error_frames = 0;
                if (!sd_ok) sd_ok = storage_mount();
                menu_open(false);
                mode = MODE_MENU;
            }
            break;
        }
        prev = p1;
    }
}

int main(void) {
    video_init();          /* sets clk_sys = 252 MHz first */
    stdio_init_all();      /* UART0 debug on GP0/GP1 */
    crash_init();          /* watchdog on; picks up why the last run failed, if it did */
    pads_init();
    audio_ring_init(&ring, ring_buf, 2048);
    audio_i2s_init(&ring);
    printf("MadDeck firmware, sys_v1 API %d\n", CART_API_VERSION);

    /* Paint the cart stack (for the [heap] high-water report), guard its
     * bottom with the MPU, and move onto it for good. */
    for (uint32_t *p = (uint32_t *)(main_stack + STACK_GUARD_BYTES);
         p < (uint32_t *)(main_stack + sizeof main_stack); p++)
        *p = 0xC0DEC0DEu;
    stack_guard_init();
    void (*loop)(void) = main_loop;
    __asm volatile("mov sp, %0\n\tblx %1" :: "r"(main_stack + sizeof main_stack), "r"(loop));
    __builtin_unreachable();
}
