/* console_sim - MadDeck desktop simulator (SDL2).
 *
 *   console_sim [game.cart | carts_dir] [options]
 *
 * With no argument (or a directory) it shows the same boot menu as the
 * hardware, listing *.cart files. See --help for options.
 */
#include <SDL.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "audio_ring.h"
#include "cart_format.h"
#include "cart_v1.h"
#include "gfx.h"
#include "menu.h"
#include "libretro_host.h"
#include "platform.h"
#include "sys_core.h"
#include "nes_runner.h"
#include "vm_wasm.h"

/* ------------------------------------------------------------- options -- */

typedef struct { int frame; uint16_t pad[2]; } input_event_t;

static struct {
    const char *target;
    const char *saves_dir;
    const char *screenshot;
    const char *wav;
    const char *core;
    int autoboot;
    int seed_set;
    uint32_t seed;
    int scale, headless, frames, quantize, mute;
    input_event_t script[256];
    int script_len;
} opt = { .saves_dir = "saves", .scale = 3 };

static void usage(void) {
    puts("usage: console_sim [game.cart | game.nes/.sfc/.md | carts_dir] [options]\n"
         "  --scale N          window scale (default 3 = 960x720)\n"
         "  --saves DIR        save directory (default ./saves)\n"
         "  --quantize         preview RP2040 RGB332 colour depth\n"
         "  --mute             no audio output\n"
         "  --headless         no window/audio (CI); use with --frames\n"
         "  --frames N         quit after N frames\n"
         "  --screenshot F.bmp write the last frame to a BMP on exit\n"
         "  --wav F.wav        record the audio output to a WAV file\n"
         "  --core CORE.so     libretro core for SNES/Genesis ROMs (default: search)\n"
         "  --autoboot         like the console: start the last/first game after 3 s\n"
         "  --seed N           fixed rand32 seed (replays give identical results)\n"
         "  --input LIST       scripted pads: frame:p1hex[:p2hex],...  e.g. 60:0008,62:0\n"
         "\n"
         "keys  P1: arrows  Z=B X=A A=Y S=X Q=L W=R  Enter=Start RShift=Select\n"
         "      P2: IJKL  G=B H=A T=Y Y=X R=L U=R  B=Start V=Select\n"
         "      Esc quit  F11 fullscreen  F12 screenshot  hold Select+Start: menu\n"
         "      Gamepads map to P1/P2 automatically (SNES layout).");
}

static int parse_args(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
#define NEXT() (i + 1 < argc ? argv[++i] : (fprintf(stderr, "%s needs a value\n", a), exit(2), ""))
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); exit(0); }
        else if (!strcmp(a, "--scale")) opt.scale = atoi(NEXT());
        else if (!strcmp(a, "--saves")) opt.saves_dir = NEXT();
        else if (!strcmp(a, "--quantize")) opt.quantize = 1;
        else if (!strcmp(a, "--mute")) opt.mute = 1;
        else if (!strcmp(a, "--headless")) opt.headless = 1;
        else if (!strcmp(a, "--frames")) opt.frames = atoi(NEXT());
        else if (!strcmp(a, "--screenshot")) opt.screenshot = NEXT();
        else if (!strcmp(a, "--wav")) opt.wav = NEXT();
        else if (!strcmp(a, "--core")) opt.core = NEXT();
        else if (!strcmp(a, "--autoboot")) opt.autoboot = 1;
        else if (!strcmp(a, "--seed")) { opt.seed = (uint32_t)strtoul(NEXT(), NULL, 0); opt.seed_set = 1; }
        else if (!strcmp(a, "--input")) {
            char *list = strdup(NEXT()), *save = NULL;
            for (char *tok = strtok_r(list, ",", &save); tok && opt.script_len < 256;
                 tok = strtok_r(NULL, ",", &save)) {
                input_event_t *e = &opt.script[opt.script_len++];
                unsigned f = 0, p1 = 0, p2 = 0;
                if (sscanf(tok, "%u:%x:%x", &f, &p1, &p2) < 2) { fprintf(stderr, "bad --input '%s'\n", tok); exit(2); }
                e->frame = (int)f; e->pad[0] = (uint16_t)p1; e->pad[1] = (uint16_t)p2;
            }
            free(list);
        }
        else if (a[0] == '-') { fprintf(stderr, "unknown option %s\n", a); usage(); return -1; }
        else opt.target = a;
#undef NEXT
    }
    if (opt.scale < 1) opt.scale = 1;
    return 0;
}

/* ------------------------------------------------------- platform state -- */

static uint16_t        g_fb[SCREEN_WIDTH * SCREEN_HEIGHT];
static uint16_t        g_pads[MAX_PLAYERS];
static char            g_save_path[512];
static cart_audio_cb_t g_audio_cb;

static uint32_t       g_ring_buf[4096];
static audio_ring_t   g_ring;
static SDL_AudioDeviceID g_audio_dev;
static FILE          *g_wav;
static uint32_t       g_wav_frames;

/* ------------------------------------------------ native sys_v1 (SDL) --- */

static void     n_clear(uint16_t c) { gfx_clear(c); }
static void     n_pset(int16_t x, int16_t y, uint16_t c) { gfx_pset(x, y, c); }
static void     n_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) { gfx_rect_fill(x, y, w, h, c); }
static void     n_blit(const uint16_t *p, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t k, uint8_t f)
                { gfx_blit(p, x, y, w, h, k, f); }
static void     n_flip(void) { /* presentation happens after cart_update returns */ }
static uint16_t n_pad(uint8_t i) { return i < MAX_PLAYERS ? g_pads[i] : 0; }
static void     n_set_audio_cb(cart_audio_cb_t cb) { g_audio_cb = cb; }
/* ticks_ms and rand32 come from host/sys_core.c, identical on every host */
static uint32_t n_ticks(void) { return sys_core_ticks_ms(); }
static uint32_t n_rand(void) { return sys_core_rand32(); }

static int32_t n_save_read(uint32_t off, void *dst, uint32_t len) {
    if ((uint64_t)off + len > MAX_SAVE_BYTES) return -1;
    FILE *f = fopen(g_save_path, "rb");
    if (!f) return 0; /* fresh cart: nothing saved yet */
    int32_t n = 0;
    if (fseek(f, (long)off, SEEK_SET) == 0) n = (int32_t)fread(dst, 1, len, f);
    fclose(f);
    return n;
}

static int32_t n_save_write(uint32_t off, const void *src, uint32_t len) {
    if ((uint64_t)off + len > MAX_SAVE_BYTES) return -1;
    mkdir(opt.saves_dir, 0755);
    FILE *f = fopen(g_save_path, "r+b");
    if (!f) f = fopen(g_save_path, "w+b");
    if (!f) return -1;
    int32_t n = -1;
    if (fseek(f, (long)off, SEEK_SET) == 0) n = (int32_t)fwrite(src, 1, len, f);
    if (fclose(f) != 0) n = -1;
    return n;
}

static const sys_v1_api_t g_native = {
    n_clear, n_pset, n_rect, n_blit, n_flip, n_pad, n_set_audio_cb,
    n_ticks, n_rand, n_save_read, n_save_write,
};

/* -------------------------------------------------------------- audio ---- */

static void sdl_audio_cb(void *ud, Uint8 *stream, int len) {
    (void)ud;
    audio_ring_pop(&g_ring, (uint32_t *)stream, (uint32_t)len / 4);
}

static void wav_header(FILE *f, uint32_t frames) {
    uint32_t data = frames * 4, riff = 36 + data, sr = AUDIO_SAMPLE_RATE, br = sr * 4, fmt = 16;
    uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
    fwrite(&br, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

/* Once per tick: run the game's audio callback on the main thread. */
static void audio_tick(void) {
    static int16_t scratch[1024 * 2];
    if (!g_audio_cb) return;
    if (opt.headless || g_wav) {
        /* deterministic: exactly one tick of audio per frame */
        g_audio_cb(scratch, AUDIO_FRAMES_PER_TICK);
        if (g_wav) { fwrite(scratch, 4, AUDIO_FRAMES_PER_TICK, g_wav); g_wav_frames += AUDIO_FRAMES_PER_TICK; }
        if (!opt.headless && g_audio_dev) {
            SDL_LockAudioDevice(g_audio_dev);
            audio_ring_push(&g_ring, scratch, AUDIO_FRAMES_PER_TICK);
            SDL_UnlockAudioDevice(g_audio_dev);
        }
        return;
    }
    audio_ring_pump(&g_ring, g_audio_cb, scratch, 1024);
}

/* -------------------------------------------------------------- input ---- */

static SDL_GameController *g_ctrl[MAX_PLAYERS];

static uint16_t keyboard_pad(const Uint8 *k, int p) {
    static const SDL_Scancode map[2][12] = {
        /* B, Y, SELECT, START, UP, DOWN, LEFT, RIGHT, A, X, L, R */
        { SDL_SCANCODE_Z, SDL_SCANCODE_A, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RETURN, SDL_SCANCODE_UP,
          SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_X, SDL_SCANCODE_S,
          SDL_SCANCODE_Q, SDL_SCANCODE_W },
        { SDL_SCANCODE_G, SDL_SCANCODE_T, SDL_SCANCODE_V, SDL_SCANCODE_B, SDL_SCANCODE_I,
          SDL_SCANCODE_K, SDL_SCANCODE_J, SDL_SCANCODE_L, SDL_SCANCODE_H, SDL_SCANCODE_Y,
          SDL_SCANCODE_R, SDL_SCANCODE_U },
    };
    uint16_t bits = 0;
    for (int b = 0; b < 12; b++) if (k[map[p][b]]) bits |= (uint16_t)(1u << b);
    if (p == 0 && k[SDL_SCANCODE_BACKSPACE]) bits |= PAD_SELECT;
    return bits;
}

static uint16_t controller_pad(SDL_GameController *c) {
    if (!c) return 0;
    static const struct { SDL_GameControllerButton b; uint16_t bit; } m[] = {
        /* SDL names buttons by position (Xbox layout); map to SNES positions */
        { SDL_CONTROLLER_BUTTON_A, PAD_B }, { SDL_CONTROLLER_BUTTON_B, PAD_A },
        { SDL_CONTROLLER_BUTTON_X, PAD_Y }, { SDL_CONTROLLER_BUTTON_Y, PAD_X },
        { SDL_CONTROLLER_BUTTON_BACK, PAD_SELECT }, { SDL_CONTROLLER_BUTTON_START, PAD_START },
        { SDL_CONTROLLER_BUTTON_DPAD_UP, PAD_UP }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, PAD_DOWN },
        { SDL_CONTROLLER_BUTTON_DPAD_LEFT, PAD_LEFT }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PAD_RIGHT },
        { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PAD_L }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_R },
    };
    uint16_t bits = 0;
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++)
        if (SDL_GameControllerGetButton(c, m[i].b)) bits |= m[i].bit;
    int ax = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
    int ay = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY);
    if (ax < -16000) bits |= PAD_LEFT;
    if (ax > 16000) bits |= PAD_RIGHT;
    if (ay < -16000) bits |= PAD_UP;
    if (ay > 16000) bits |= PAD_DOWN;
    return bits;
}

static void open_controllers(void) {
    int slot = 0;
    for (int i = 0; i < SDL_NumJoysticks() && slot < MAX_PLAYERS; i++) {
        if (!SDL_IsGameController(i)) continue;
        if (g_ctrl[slot]) SDL_GameControllerClose(g_ctrl[slot]);
        g_ctrl[slot++] = SDL_GameControllerOpen(i);
    }
}

static void poll_pads(int frame) {
    static uint16_t scripted[2];
    for (int i = 0; i < opt.script_len; i++)
        if (opt.script[i].frame == frame) { scripted[0] = opt.script[i].pad[0]; scripted[1] = opt.script[i].pad[1]; }
    for (int p = 0; p < MAX_PLAYERS; p++) {
        uint16_t bits = scripted[p];
        if (!opt.headless) bits |= keyboard_pad(SDL_GetKeyboardState(NULL), p) | controller_pad(g_ctrl[p]);
        g_pads[p] = bits;
    }
}

/* ------------------------------------------------------------- carts ----- */

static uint8_t *g_cart_data;
static char     g_cart_title[32];
static int      g_is_nes;   /* running an iNES ROM instead of a Wasm cart */
static int      g_is_lr;    /* running a SNES/Genesis ROM through libretro */

static int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }

static uint8_t *read_file(const char *path, uint32_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (n > 0 && n < 64L * 1024 * 1024) ? malloc((size_t)n) : NULL;
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
    fclose(f);
    *size = (uint32_t)n;
    return buf;
}

static void cart_stop(void) {
    if (g_is_nes) nesrun_stop();
    if (g_is_lr) lr_stop();
    vm_unload();
    g_audio_cb = NULL;
    g_is_nes = g_is_lr = 0;
    free(g_cart_data);
    g_cart_data = NULL;
}

/* Play one tick of audio produced by the NES core (push model). */
static void audio_push(const int16_t *frames) {
    if (g_wav) { fwrite(frames, 4, AUDIO_FRAMES_PER_TICK, g_wav); g_wav_frames += AUDIO_FRAMES_PER_TICK; }
    if (!opt.headless && g_audio_dev) audio_ring_push(&g_ring, frames, AUDIO_FRAMES_PER_TICK);
}

static const char *cart_start(const char *path) {
    static char err[160];
    uint32_t size = 0;
    cart_stop();
    g_cart_data = read_file(path, &size);
    if (!g_cart_data) { snprintf(err, sizeof err, "cannot read %s", path); return err; }
    int kind = rom_kind(path);
    if (kind == ROM_SNES || kind == ROM_GENESIS) {
        free(g_cart_data); g_cart_data = NULL;   /* the core loads the file itself */
        char save_name[64];
        save_name_from_path(path, save_name, sizeof save_name);
        mkdir(opt.saves_dir, 0755);
        snprintf(g_save_path, sizeof g_save_path, "%s/%s", opt.saves_dir, save_name);
        title_from_path(path, g_cart_title, sizeof g_cart_title);
        const char *e = lr_start(path, opt.core, g_save_path, g_pads);
        if (!e) g_is_lr = 1;
        return e;
    }
    if (path_is_nes(path)) {
        char save_name[64];
        save_name_from_path(path, save_name, sizeof save_name);
        snprintf(g_save_path, sizeof g_save_path, "%s/%s", opt.saves_dir, save_name);
        title_from_path(path, g_cart_title, sizeof g_cart_title);
        g_is_nes = 1;
        return nesrun_start(g_cart_data, size, &g_native);
    }
    const cart_header_t *h = (const cart_header_t *)g_cart_data;
    const char *why = cart_header_check(h, size);
    if (why) return why;
    if (cart_crc32(0, g_cart_data + sizeof *h, size - sizeof *h) != h->crc32) return "CRC mismatch (corrupt cart)";

    char save_name[48];
    cart_save_name(h, save_name, sizeof save_name);
    snprintf(g_save_path, sizeof g_save_path, "%s/%s", opt.saves_dir, save_name);
    cart_field_str(g_cart_title, sizeof g_cart_title, h->title, sizeof h->title);

    g_audio_cb = NULL;
    sys_core_start(opt.seed_set ? opt.seed : (uint32_t)time(NULL) ^ (uint32_t)SDL_GetPerformanceCounter());
    if ((why = vm_load(g_cart_data + h->code_offset, h->code_size, &g_native))) return why;
    if ((why = vm_init())) return why;
    return NULL;
}

static int cmp_entries(const void *a, const void *b) {
    return strcasecmp(((const menu_entry_t *)a)->title, ((const menu_entry_t *)b)->title);
}

static void scan_carts(menu_t *m, const char *dir) {
    menu_reset(m);
    DIR *d = opendir(dir);
    if (!d) { m->status = "CART DIRECTORY NOT FOUND"; return; }
    struct dirent *de;
    while ((de = readdir(d)) && m->count < MENU_MAX_CARTS) {
        size_t n = strlen(de->d_name);
        int is_cart = n >= 6 && !strcasecmp(de->d_name + n - 5, ".cart");
        int rk = rom_kind(de->d_name);
        if (!is_cart && !rk) continue;
        menu_entry_t *e = &m->entries[m->count];
        snprintf(e->path, sizeof e->path, "%s/%s", dir, de->d_name);
        if (rk) {
            title_from_path(de->d_name, e->title, sizeof e->title);
            snprintf(e->author, sizeof e->author, "%s", rom_kind_name(rk));
            e->kind = rk == ROM_NES ? MENU_KIND_NES : rk == ROM_SNES ? MENU_KIND_SNES : MENU_KIND_GENESIS;
            m->count++;
            continue;
        }
        e->kind = MENU_KIND_CART;
        FILE *f = fopen(e->path, "rb");
        if (!f) continue;
        cart_header_t h;
        size_t got = fread(&h, 1, sizeof h, f);
        fseek(f, 0, SEEK_END);
        e->size = (uint32_t)ftell(f);
        fclose(f);
        if (got != sizeof h || cart_header_check(&h, e->size)) continue;
        cart_field_str(e->title, sizeof e->title, h.title, sizeof h.title);
        cart_field_str(e->author, sizeof e->author, h.author, sizeof h.author);
        m->count++;
    }
    closedir(d);
    menu_sort(m, 0);
    qsort(m->entries, (size_t)m->count, sizeof m->entries[0], cmp_entries);
}

/* ------------------------------------------------------------ output ----- */

static void fb_to_display(uint16_t *out) {
    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; i++) {
        uint16_t c = g_fb[i];
        if (opt.quantize) { /* RGB565 -> RGB332 -> RGB565, like the RP2040 firmware */
            unsigned r = (c >> 13) & 7, g = (c >> 8) & 7, b = (c >> 3) & 3;
            c = (uint16_t)(((r * 31 / 7) << 11) | ((g * 63 / 7) << 5) | (b * 31 / 3));
        }
        out[i] = c;
    }
}

static int save_bmp(const char *path) {
    static uint16_t px[SCREEN_WIDTH * SCREEN_HEIGHT];
    fb_to_display(px);
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(px, SCREEN_WIDTH, SCREEN_HEIGHT, 16,
                                                        SCREEN_WIDTH * 2, SDL_PIXELFORMAT_RGB565);
    if (!s) return -1;
    int r = SDL_SaveBMP(s, path);
    SDL_FreeSurface(s);
    if (r == 0) printf("screenshot: %s\n", path);
    return r;
}

/* -------------------------------------------------------------- main ----- */

enum { MODE_MENU, MODE_GAME, MODE_ERROR };

int main(int argc, char **argv) {
    if (parse_args(argc, argv)) return 2;
    if (opt.headless) {
        SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | (opt.headless ? 0 : SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER)) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    gfx_bind(g_fb);
    audio_ring_init(&g_ring, g_ring_buf, 4096);

    SDL_Window *win = NULL; SDL_Renderer *ren = NULL; SDL_Texture *tex = NULL;
    if (!opt.headless) {
        win = SDL_CreateWindow("MadDeck", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               SCREEN_WIDTH * opt.scale, SCREEN_HEIGHT * opt.scale, SDL_WINDOW_RESIZABLE);
        ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED) : NULL;
        if (!ren && win) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if (!ren) { fprintf(stderr, "SDL window: %s\n", SDL_GetError()); return 1; }
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        SDL_RenderSetLogicalSize(ren, SCREEN_WIDTH, SCREEN_HEIGHT);
        SDL_RenderSetIntegerScale(ren, SDL_TRUE);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, SCREEN_WIDTH, SCREEN_HEIGHT);
        open_controllers();
        if (!opt.mute) {
            SDL_AudioSpec want = {0}, have;
            want.freq = AUDIO_SAMPLE_RATE; want.format = AUDIO_S16LSB; want.channels = 2;
            want.samples = 512; want.callback = sdl_audio_cb;
            g_audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
            if (g_audio_dev) SDL_PauseAudioDevice(g_audio_dev, 0);
            else fprintf(stderr, "audio disabled: %s\n", SDL_GetError());
        }
    }
    if (opt.wav) {
        g_wav = fopen(opt.wav, "wb");
        if (g_wav) wav_header(g_wav, 0);
    }

    static menu_t menu;
    char cart_dir[400] = "carts";
    int mode = MODE_MENU;
    const char *error = NULL;
    int exit_code = 0;

    if (opt.target && !is_dir(opt.target)) {
        snprintf(cart_dir, sizeof cart_dir, "%s", opt.target);
        char *slash = strrchr(cart_dir, '/');
        if (slash) *slash = 0; else strcpy(cart_dir, ".");
        error = cart_start(opt.target);
        mode = error ? MODE_ERROR : MODE_GAME;
        if (error) { fprintf(stderr, "console_sim: %s: %s\n", opt.target, error); exit_code = 1; }
    } else {
        if (opt.target) snprintf(cart_dir, sizeof cart_dir, "%s", opt.target);
        scan_carts(&menu, cart_dir);
        if (opt.autoboot) {
            char last[400] = "", lp[512];
            snprintf(lp, sizeof lp, "%s/lastgame.txt", opt.saves_dir);
            FILE *f = fopen(lp, "r");
            if (f) { if (!fgets(last, sizeof last, f)) last[0] = 0; fclose(f); }
            last[strcspn(last, "\r\n")] = 0;
            menu_arm_autoboot(&menu, last, 0);
        }
    }

    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t tick = freq / TARGET_FPS;
    uint64_t next = SDL_GetPerformanceCounter();
    uint64_t fps_t0 = next;
    int frame = 0, fps_frames = 0, combo = 0, running = 1;
    uint16_t prev_pad = 0;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = 0;
            else if (ev.type == SDL_CONTROLLERDEVICEADDED || ev.type == SDL_CONTROLLERDEVICEREMOVED) open_controllers();
            else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                if (ev.key.keysym.sym == SDLK_ESCAPE) running = 0;
                else if (ev.key.keysym.sym == SDLK_F11 && win) {
                    int fs = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP;
                    SDL_SetWindowFullscreen(win, fs ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
                } else if (ev.key.keysym.sym == SDLK_F12) {
                    char name[64]; snprintf(name, sizeof name, "screenshot_%ld.bmp", (long)time(NULL));
                    save_bmp(name);
                }
            }
        }

        poll_pads(frame);
        uint16_t p1 = g_pads[0];

        switch (mode) {
        case MODE_MENU: {
            int pick = menu_frame(&menu, p1);
            if (pick >= 0) {
                error = cart_start(menu.entries[pick].path);
                if (!error) {   /* remember it for --autoboot, like the console */
                    char lp[512];
                    snprintf(lp, sizeof lp, "%s/lastgame.txt", opt.saves_dir);
                    mkdir(opt.saves_dir, 0755);
                    FILE *f = fopen(lp, "w");
                    if (f) { fputs(menu.entries[pick].path, f); fclose(f); }
                }
                mode = error ? MODE_ERROR : MODE_GAME;
                combo = 0;
            }
            break;
        }
        case MODE_GAME:
            if (g_is_nes) {
                audio_push(nesrun_frame(0));
            } else if (g_is_lr) {
                audio_push(lr_frame());
            } else {
                if ((error = vm_update())) { mode = MODE_ERROR; cart_stop(); break; }
                vm_flip_requested();
                sys_core_frame_done();
                audio_tick();
                if ((error = vm_last_error())) { mode = MODE_ERROR; cart_stop(); break; }
            }
            combo = ((p1 & (PAD_SELECT | PAD_START)) == (PAD_SELECT | PAD_START)) ? combo + 1 : 0;
            if (combo >= TARGET_FPS) {
                cart_stop();
                scan_carts(&menu, cart_dir);
                mode = MODE_MENU;
            }
            break;
        case MODE_ERROR:
            menu_draw_message("CART ERROR", error, "PRESS START FOR MENU");
            if ((p1 & ~prev_pad) & PAD_START) { scan_carts(&menu, cart_dir); mode = MODE_MENU; }
            if (opt.headless) { fprintf(stderr, "console_sim: error: %s\n", error); exit_code = 1; running = 0; }
            break;
        }
        prev_pad = p1;
        frame++;
        if (opt.frames && frame >= opt.frames) running = 0;

        if (!opt.headless) {
            void *pixels; int pitch;
            if (SDL_LockTexture(tex, NULL, &pixels, &pitch) == 0) {
                if (pitch == SCREEN_WIDTH * 2) fb_to_display(pixels);
                SDL_UnlockTexture(tex);
            }
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, NULL, NULL);
            SDL_RenderPresent(ren);

            /* fixed 60 Hz timestep, independent of the monitor's refresh rate */
            next += tick;
            uint64_t now = SDL_GetPerformanceCounter();
            if (now < next) {
                uint64_t wait_ms = (next - now) * 1000 / freq;
                if (wait_ms > 1) SDL_Delay((Uint32)(wait_ms - 1));
                while (SDL_GetPerformanceCounter() < next) { }
            } else if (now - next > tick * 8) {
                next = now; /* fell far behind (debugger, window drag): resync */
            }
            if (++fps_frames == 60) {
                double secs = (double)(SDL_GetPerformanceCounter() - fps_t0) / (double)freq;
                char title[96];
                snprintf(title, sizeof title, "MadDeck - %s - %.1f fps",
                         mode == MODE_GAME ? g_cart_title : "menu", 60.0 / secs);
                SDL_SetWindowTitle(win, title);
                fps_t0 = SDL_GetPerformanceCounter();
                fps_frames = 0;
            }
        }
    }

    if (opt.screenshot) save_bmp(opt.screenshot);
    if (g_wav) { wav_header(g_wav, g_wav_frames); fclose(g_wav); }
    if (opt.headless && mode == MODE_GAME) printf("console_sim: ran %d frames of '%s' OK\n", frame, g_cart_title);
    cart_stop();
    if (g_audio_dev) SDL_CloseAudioDevice(g_audio_dev);
    SDL_Quit();
    return exit_code;
}
