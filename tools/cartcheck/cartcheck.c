/* cartcheck - headless conformance runner for .cart files.
 *
 * Runs a cart on the shared host core (host/: cart validation, wasm3 bridge,
 * rasterizer, sys_core) with scripted input, a fixed seed and an in-memory
 * save slot, then prints digests of everything the cart did. Build it for
 * any platform: if two platforms print the same digest, the cart executed
 * identically on both. Plain C99 + stdio: Linux, Windows (mingw-w64), and
 * bare-metal Cortex-M (newlib semihosting, run under QEMU) all build it.
 *
 *   cartcheck game.cart [--frames N] [--seed N] [--input "frame:p1hex[:p2hex],..."]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cart_format.h"
#include "cart_v1.h"
#include "gfx.h"
#include "sys_core.h"
#include "vm_wasm.h"

#if CONSOLE_FB_BPP != 16
#error "cartcheck hashes the RGB565 framebuffer: build with CONSOLE_FB_BPP=16"
#endif

static uint16_t        g_fb[SCREEN_WIDTH * SCREEN_HEIGHT];
static uint16_t        g_pads[MAX_PLAYERS];
static uint8_t         g_save[MAX_SAVE_BYTES];
static uint32_t        g_save_len;
static cart_audio_cb_t g_audio_cb;

static void     n_clear(uint16_t c) { gfx_clear(c); }
static void     n_pset(int16_t x, int16_t y, uint16_t c) { gfx_pset(x, y, c); }
static void     n_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) { gfx_rect_fill(x, y, w, h, c); }
static void     n_blit(const uint16_t *p, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t k, uint8_t f)
                { gfx_blit(p, x, y, w, h, k, f); }
static void     n_flip(void) {}
static uint16_t n_pad(uint8_t i) { return i < MAX_PLAYERS ? g_pads[i] : 0; }
static void     n_set_audio_cb(cart_audio_cb_t cb) { g_audio_cb = cb; }
static uint32_t n_ticks(void) { return sys_core_ticks_ms(); }
static uint32_t n_rand(void) { return sys_core_rand32(); }
/* bounds are checked in vm_wasm.c before these are called */
static int32_t n_save_read(uint32_t off, void *dst, uint32_t len) {
    if (off >= g_save_len) return 0;
    if (len > g_save_len - off) len = g_save_len - off;
    memcpy(dst, g_save + off, len);
    return (int32_t)len;
}
static int32_t n_save_write(uint32_t off, const void *src, uint32_t len) {
    memcpy(g_save + off, src, len);
    if (off + len > g_save_len) g_save_len = off + len;
    return (int32_t)len;
}
static const sys_v1_api_t native = {
    n_clear, n_pset, n_rect, n_blit, n_flip, n_pad, n_set_audio_cb,
    n_ticks, n_rand, n_save_read, n_save_write,
};

typedef struct { int frame; uint16_t pad[2]; } input_event_t;
#define CARTCHECK_FILE_CHUNK 65536   /* carts are < 64 KiB: one buffer of this size */

static uint8_t *read_file(const char *path, uint32_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *buf = NULL;
    size_t cap = 0, n = 0, got;
    do {                                   /* no fseek/ftell: semihosting-safe */
        if (n == cap) {
            cap = cap ? cap * 2 : CARTCHECK_FILE_CHUNK;
            uint8_t *nb = realloc(buf, cap);
            if (!nb) { free(buf); fclose(f); return NULL; }
            buf = nb;
        }
        got = fread(buf + n, 1, cap - n, f);
        n += got;
    } while (got);
    fclose(f);
    *size = (uint32_t)n;
    return buf;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* Platform hooks (bare-metal builds report native stack use). */
#ifdef CARTCHECK_BAREMETAL
void        baremetal_init(void);
void        baremetal_stack_reset(void);
uint32_t    baremetal_stack_used(void);
uint32_t    baremetal_heap_bytes(void);
uint32_t    baremetal_heap_in_use(void);
const char *baremetal_platform(void);
#define PLATFORM_NAME baremetal_platform()
#elif defined(_WIN64)
#define PLATFORM_NAME "windows-x86_64"
#elif defined(_WIN32)
#define PLATFORM_NAME "windows-x86"
#elif defined(__linux__) && defined(__x86_64__)
#define PLATFORM_NAME "linux-x86_64"
#elif defined(__linux__) && defined(__aarch64__)
#define PLATFORM_NAME "linux-aarch64"
#elif defined(__linux__) && defined(__arm__)
#define PLATFORM_NAME "linux-arm"
#else
#define PLATFORM_NAME "other"
#endif

int main(int argc, char **argv) {
#ifdef CARTCHECK_BAREMETAL
    baremetal_init();
#endif
    const char *path = NULL;
    int frames = 600;
    uint32_t seed = 1;
    static input_event_t script[256];
    int nscript = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) {
            const char *s = argv[++i];
            while (*s && nscript < 256) {
                unsigned f = 0, p1 = 0, p2 = 0;
                int k = sscanf(s, "%u:%x:%x", &f, &p1, &p2);
                if (k < 2) { fprintf(stderr, "bad --input near '%s'\n", s); return 2; }
                script[nscript].frame = (int)f;
                script[nscript].pad[0] = (uint16_t)p1;
                script[nscript].pad[1] = (uint16_t)(k == 3 ? p2 : 0);
                nscript++;
                s = strchr(s, ',');
                if (!s) break;
                s++;
            }
        } else if (argv[i][0] != '-') path = argv[i];
        else { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
    }
    if (!path) {
        puts("usage: cartcheck game.cart [--frames N] [--seed N] [--input \"frame:p1hex[:p2hex],...\"]");
        return 2;
    }

    uint32_t size = 0;
    uint8_t *data = read_file(path, &size);
    if (!data) { fprintf(stderr, "cartcheck: cannot read %s\n", path); return 1; }
    cart_header_t h;
    if (size < sizeof h) { fprintf(stderr, "cartcheck: file too small\n"); return 1; }
    memcpy(&h, data, sizeof h);
    const char *err = cart_header_check(&h, size);
    if (err) { printf("load error: %s\n", err); return 1; }
    char title[sizeof h.title + 1];
    cart_field_str(title, sizeof title, h.title, sizeof h.title);

    gfx_bind(g_fb);
    gfx_clear(0);
    uint32_t trace = 0, video = 0, audio = 0;
    vm_set_trace(&trace);
    sys_core_start(seed);

    printf("cartcheck %s: '%s' frames=%d seed=%u\n", PLATFORM_NAME, title, frames, (unsigned)seed);
    err = vm_load(data + h.code_offset, h.code_size, &native);
#ifdef CARTCHECK_BAREMETAL
    uint32_t load_stack = baremetal_stack_used();
    uint32_t heap_vm = baremetal_heap_in_use() - size;
    baremetal_stack_reset();
#endif
    if (!err) err = vm_init();
#ifdef CARTCHECK_BAREMETAL
    uint32_t init_stack = baremetal_stack_used();
    baremetal_stack_reset();
#endif
    int f = 0, si = 0;
    static int16_t pcm[AUDIO_FRAMES_PER_TICK * 2];
    for (; !err && f < frames; f++) {
        while (si < nscript && script[si].frame <= f) {
            g_pads[0] = script[si].pad[0];
            g_pads[1] = script[si].pad[1];
            si++;
        }
        if ((err = vm_update())) break;
        vm_flip_requested();
        sys_core_frame_done();
        if (g_audio_cb) {            /* exactly one tick of audio per frame */
            g_audio_cb(pcm, AUDIO_FRAMES_PER_TICK);
            if ((err = vm_last_error())) break;
            audio = cart_crc32(audio, pcm, sizeof pcm);
        }
        video = cart_crc32(video, g_fb, sizeof g_fb);
    }
    if (err) printf("trap: frame %d: %s\n", f, err);
    else printf("ran: %d frames\n", f);

    /* vmtest-style result block in the save slot: "VMST", n, results[n] */
    if (g_save_len >= 8 && le32(g_save) == 0x54534D56u) {
        uint32_t n = le32(g_save + 4);
        for (uint32_t i = 0; i < n && 8 + i * 4 + 4 <= g_save_len; i++)
            printf("result[%u]: %08x\n", (unsigned)i, (unsigned)le32(g_save + 8 + i * 4));
    }
    printf("depth:  %u Wasm calls deep (max)\n", (unsigned)vm_max_call_depth());
    uint32_t save_crc = cart_crc32(0, g_save, g_save_len);
    printf("trace:  %08x\nvideo:  %08x\naudio:  %08x\nsave:   %08x (%u bytes)\n",
           (unsigned)trace, (unsigned)video, (unsigned)audio, (unsigned)save_crc, (unsigned)g_save_len);
    uint8_t all[16];
    uint32_t parts[4] = {trace, video, audio, save_crc};
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++) all[i * 4 + k] = (uint8_t)(parts[i] >> (8 * k));
    printf("digest: %08x\n", (unsigned)cart_crc32(0, all, sizeof all));
#ifdef CARTCHECK_BAREMETAL
    /* The RP2040 numbers: same CPU, compiler, newlib and wasm3 build as the firmware. */
    uint32_t frame_stack = baremetal_stack_used();
    uint32_t peak = load_stack > init_stack ? load_stack : init_stack;
    if (frame_stack > peak) peak = frame_stack;
    printf("native stack used: %u bytes (load %u, cart_init %u, frames %u)\n",
           (unsigned)peak, (unsigned)load_stack, (unsigned)init_stack, (unsigned)frame_stack);
    printf("wasm3 heap: %u bytes\n", (unsigned)(heap_vm + size - CARTCHECK_FILE_CHUNK));
#endif
    vm_set_trace(NULL);
    vm_unload();
    free(data);
    return 0;
}
