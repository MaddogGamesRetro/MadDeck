/* cart_rt.c - guest-side runtime linked into every WebAssembly cartridge.
 *
 * Games are written against the plain C API in spec/cart_v1.h. Function
 * pointers cannot cross the Wasm sandbox boundary, so this file builds a
 * sys_v1_api_t whose members forward to Wasm imports (module "sys_v1"), and
 * exports the fixed entry points the console calls. See docs/cart_format.md.
 *
 * Build: clang --target=wasm32 -mcpu=mvp -nostdlib (see sdk/cart.cmake).
 */
#include "cart_v1.h"

#define IMPORT(name) __attribute__((import_module("sys_v1"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name), used))

IMPORT("clear")      void     imp_clear(uint32_t c);
IMPORT("pset")       void     imp_pset(int32_t x, int32_t y, uint32_t c);
IMPORT("rect_fill")  void     imp_rect_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c);
IMPORT("blit")       void     imp_blit(const uint16_t *px, int32_t x, int32_t y, int32_t w, int32_t h,
                                       uint32_t key, uint32_t flags);
IMPORT("flip")       void     imp_flip(void);
IMPORT("pad")        uint32_t imp_pad(uint32_t player);
IMPORT("audio_enable") void   imp_audio_enable(uint32_t on);
IMPORT("ticks_ms")   uint32_t imp_ticks_ms(void);
IMPORT("rand32")     uint32_t imp_rand32(void);
IMPORT("save_read")  int32_t  imp_save_read(uint32_t off, void *dst, uint32_t len);
IMPORT("save_write") int32_t  imp_save_write(uint32_t off, const void *src, uint32_t len);

static void     w_clear(uint16_t c) { imp_clear(c); }
static void     w_pset(int16_t x, int16_t y, uint16_t c) { imp_pset(x, y, c); }
static void     w_rect_fill(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) { imp_rect_fill(x, y, w, h, c); }
static void     w_blit(const uint16_t *p, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t k, uint8_t f)
                { imp_blit(p, x, y, w, h, k, f); }
static void     w_flip(void) { imp_flip(); }
static uint16_t w_pad(uint8_t i) { return (uint16_t)imp_pad(i); }
static uint32_t w_ticks(void) { return imp_ticks_ms(); }
static uint32_t w_rand(void) { return imp_rand32(); }
static int32_t  w_save_read(uint32_t o, void *d, uint32_t n) { return imp_save_read(o, d, n); }
static int32_t  w_save_write(uint32_t o, const void *s, uint32_t n) { return imp_save_write(o, s, n); }

static cart_audio_cb_t g_audio_cb;
static void w_set_audio_cb(cart_audio_cb_t cb) { g_audio_cb = cb; imp_audio_enable(cb != 0); }

static const sys_v1_api_t g_api = {
    w_clear, w_pset, w_rect_fill, w_blit, w_flip, w_pad, w_set_audio_cb,
    w_ticks, w_rand, w_save_read, w_save_write,
};

/* Audio is rendered in chunks into this buffer, which the host reads out of
 * linear memory. 1024 frames covers one 735-frame tick with headroom. */
#define CART_RT_AUDIO_MAX_FRAMES 1024
static int16_t g_audio_buf[CART_RT_AUDIO_MAX_FRAMES * 2];

EXPORT("cart_v1_init")      void cart_v1_init(void) { cart_init(&g_api); }
EXPORT("cart_v1_update")    void cart_v1_update(void) { cart_update(); }
EXPORT("cart_v1_audio_buf") int16_t *cart_v1_audio_buf(void) { return g_audio_buf; }
EXPORT("cart_v1_audio")     uint32_t cart_v1_audio(uint32_t frames) {
    if (frames > CART_RT_AUDIO_MAX_FRAMES) frames = CART_RT_AUDIO_MAX_FRAMES;
    if (!g_audio_cb) {
        for (uint32_t i = 0; i < frames * 2; i++) g_audio_buf[i] = 0;
        return frames;
    }
    g_audio_cb(g_audio_buf, frames);
    return frames;
}

/* Freestanding builds still get memset/memcpy calls emitted by the compiler. */
void *memset(void *d, int c, size_t n) {
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *p = d; const unsigned char *q = s;
    while (n--) *p++ = *q++;
    return d;
}
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *p = d; const unsigned char *q = s;
    if (p < q) { while (n--) *p++ = *q++; }
    else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
