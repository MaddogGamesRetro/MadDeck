/* vm_wasm.c - bridges the "sys_v1" Wasm imports (see sdk/cart_rt.c and
 * docs/cart_format.md) onto the platform's native sys_v1_api_t. */
#include "vm_wasm.h"
#include "wasm3.h"
#include "cart_format.h"   /* cart_crc32 */
#include <string.h>

#ifndef VM_WASM_STACK_BYTES
#error "VM_WASM_STACK_BYTES must come from cmake/maddeck.cmake (same on every host)"
#endif

static IM3Environment g_env;
static IM3Runtime     g_rt;
static IM3Function    g_fn_init, g_fn_update, g_fn_audio, g_fn_audio_buf;
static const sys_v1_api_t *g_native;
static const char    *g_error;
static int            g_flip;

/* ---- conformance trace ------------------------------------------------------
 * When enabled, every call a cart makes is folded into a CRC32 together with
 * its arguments, results and data. Two hosts that report the same digest for
 * the same cart + inputs executed it identically (tools: cartcheck). */
static uint32_t *g_trace;

static void tr_bytes(const void *p, uint32_t n) { *g_trace = cart_crc32(*g_trace, p, n); }
static void tr(uint32_t id, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint8_t v[20];
    uint32_t w[5] = {id, a, b, c, d};
    for (int i = 0; i < 5; i++)   /* fixed little-endian layout on every host */
        for (int k = 0; k < 4; k++) v[i * 4 + k] = (uint8_t)(w[i] >> (8 * k));
    tr_bytes(v, sizeof v);
}
#define TR(id, a, b, c, d) do { if (g_trace) tr((id), (uint32_t)(a), (uint32_t)(b), (uint32_t)(c), (uint32_t)(d)); } while (0)

void vm_set_trace(uint32_t *crc) { g_trace = crc; }

/* ---- imports --------------------------------------------------------------*/

m3ApiRawFunction(w_clear)     { m3ApiGetArg(uint32_t, c); TR(1, c, 0, 0, 0);
                                g_native->clear((uint16_t)c); m3ApiSuccess(); }
m3ApiRawFunction(w_pset)      { m3ApiGetArg(int32_t, x); m3ApiGetArg(int32_t, y); m3ApiGetArg(uint32_t, c);
                                TR(2, x, y, c, 0);
                                g_native->pset((int16_t)x, (int16_t)y, (uint16_t)c); m3ApiSuccess(); }
m3ApiRawFunction(w_rect_fill) { m3ApiGetArg(int32_t, x); m3ApiGetArg(int32_t, y); m3ApiGetArg(int32_t, w);
                                m3ApiGetArg(int32_t, h); m3ApiGetArg(uint32_t, c);
                                TR(3, x, y, w, h); TR(3, c, 0, 0, 0);
                                g_native->rect_fill((int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, (uint16_t)c);
                                m3ApiSuccess(); }

m3ApiRawFunction(w_blit) {
    m3ApiGetArg(uint32_t, ptr); m3ApiGetArg(int32_t, x); m3ApiGetArg(int32_t, y);
    m3ApiGetArg(int32_t, w);    m3ApiGetArg(int32_t, h); m3ApiGetArg(uint32_t, key);
    m3ApiGetArg(uint32_t, flags);
    TR(4, x, y, w, h); TR(4, key, flags, 0, 0);
    if (w <= 0 || h <= 0) m3ApiSuccess();
    if (w > 4096 || h > 4096 || (ptr & 1)) m3ApiTrap("blit: bad sprite size or unaligned pixels");
    const uint16_t *px = (const uint16_t *)m3ApiOffsetToPtr(ptr);
    m3ApiCheckMem(px, (uint32_t)w * (uint32_t)h * 2u);
    if (g_trace) tr_bytes(px, (uint32_t)w * (uint32_t)h * 2u);
    g_native->blit(px, (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, (uint16_t)key, (uint8_t)flags);
    m3ApiSuccess();
}

m3ApiRawFunction(w_flip)      { TR(5, 0, 0, 0, 0); g_flip = 1; g_native->flip(); m3ApiSuccess(); }
m3ApiRawFunction(w_pad)       { m3ApiReturnType(uint32_t); m3ApiGetArg(uint32_t, i);
                                uint32_t v = i < MAX_PLAYERS ? g_native->pad((uint8_t)i) : 0;
                                TR(6, i, v, 0, 0); m3ApiReturn(v); }
m3ApiRawFunction(w_ticks_ms)  { m3ApiReturnType(uint32_t); uint32_t v = g_native->ticks_ms();
                                TR(7, v, 0, 0, 0); m3ApiReturn(v); }
m3ApiRawFunction(w_rand32)    { m3ApiReturnType(uint32_t); uint32_t v = g_native->rand32();
                                TR(8, v, 0, 0, 0); m3ApiReturn(v); }

/* Saves: the size limit is checked here, so every host rejects the same calls. */
m3ApiRawFunction(w_save_read) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, off); m3ApiGetArg(uint32_t, ptr); m3ApiGetArg(uint32_t, len);
    int32_t n = 0;
    if ((uint64_t)off + len > MAX_SAVE_BYTES) n = -1;
    else if (len) {
        void *dst = m3ApiOffsetToPtr(ptr);
        m3ApiCheckMem(dst, len);
        n = g_native->save_read(off, dst, len);
        if (g_trace && n > 0) tr_bytes(dst, (uint32_t)n);
    }
    TR(9, off, len, n, 0);
    m3ApiReturn(n);
}
m3ApiRawFunction(w_save_write) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, off); m3ApiGetArg(uint32_t, ptr); m3ApiGetArg(uint32_t, len);
    int32_t n = 0;
    if ((uint64_t)off + len > MAX_SAVE_BYTES) n = -1;
    else if (len) {
        const void *src = m3ApiOffsetToPtr(ptr);
        m3ApiCheckMem(src, len);
        if (g_trace) tr_bytes(src, len);
        n = g_native->save_write(off, src, len);
    }
    TR(10, off, len, n, 0);
    m3ApiReturn(n);
}

/* Audio: the guest keeps its C callback; we register a native trampoline with
 * the platform, which calls it from the main loop between updates. */
static void audio_trampoline(int16_t *out, size_t frames) {
    while (frames) {
        uint32_t chunk = frames > 1024 ? 1024 : (uint32_t)frames;
        uint32_t done = 0, bufptr = 0, memsize = 0;
        const char *err = m3_CallV(g_fn_audio, chunk);
        if (!err) err = m3_GetResultsV(g_fn_audio, &done);
        if (!err) err = m3_CallV(g_fn_audio_buf);
        if (!err) err = m3_GetResultsV(g_fn_audio_buf, &bufptr);
        uint8_t *mem = err ? NULL : m3_GetMemory(g_rt, &memsize, 0);
        if (err || !mem || done == 0 || done > chunk || (bufptr & 1) ||
            (uint64_t)bufptr + done * 4u > memsize) {
            if (!g_error) g_error = err ? err : "audio: bad buffer";
            memset(out, 0, frames * 4);
            g_native->set_audio_callback(NULL);
            return;
        }
        memcpy(out, mem + bufptr, done * 4u);
        if (g_trace) { TR(11, chunk, done, 0, 0); tr_bytes(mem + bufptr, done * 4u); }
        out += done * 2; frames -= done;
    }
}
m3ApiRawFunction(w_audio_enable) {
    m3ApiGetArg(uint32_t, on);
    g_native->set_audio_callback(on && g_fn_audio && g_fn_audio_buf ? audio_trampoline : NULL);
    m3ApiSuccess();
}

/* ---- lifecycle ------------------------------------------------------------*/

static const char *link(IM3Module m, const char *name, const char *sig, M3RawCall fn) {
    M3Result r = m3_LinkRawFunction(m, "sys_v1", name, sig, fn);
    return (r == m3Err_functionLookupFailed) ? NULL : r; /* unused import is fine */
}

extern uint32_t m3_maddeck_call_depth, m3_maddeck_call_depth_max;   /* host/wasm3_limits.c */
uint32_t vm_max_call_depth(void) { return m3_maddeck_call_depth_max; }

const char *vm_load(const uint8_t *code, uint32_t size, const sys_v1_api_t *native) {
    vm_unload();
    m3_maddeck_call_depth = m3_maddeck_call_depth_max = 0;
    g_native = native;
    g_env = m3_NewEnvironment();
    if (!g_env) return "out of memory (env)";
    g_rt = m3_NewRuntime(g_env, VM_WASM_STACK_BYTES, NULL);
    if (!g_rt) return "out of memory (runtime)";

    IM3Module mod;
    M3Result r = m3_ParseModule(g_env, &mod, code, size);
    if (r) return r;
    r = m3_LoadModule(g_rt, mod);
    if (r) { m3_FreeModule(mod); return r; }

    if ((r = link(mod, "clear", "v(i)", &w_clear)) ||
        (r = link(mod, "pset", "v(iii)", &w_pset)) ||
        (r = link(mod, "rect_fill", "v(iiiii)", &w_rect_fill)) ||
        (r = link(mod, "blit", "v(iiiiiii)", &w_blit)) ||
        (r = link(mod, "flip", "v()", &w_flip)) ||
        (r = link(mod, "pad", "i(i)", &w_pad)) ||
        (r = link(mod, "audio_enable", "v(i)", &w_audio_enable)) ||
        (r = link(mod, "ticks_ms", "i()", &w_ticks_ms)) ||
        (r = link(mod, "rand32", "i()", &w_rand32)) ||
        (r = link(mod, "save_read", "i(iii)", &w_save_read)) ||
        (r = link(mod, "save_write", "i(iii)", &w_save_write)))
        return r;

    /* Compile every function now, not lazily on first call: compilation
     * then happens at a shallow native stack depth (wasm3's compiler keeps a
     * large struct on the C stack), and a cart with a bad function is
     * rejected at load time on every host instead of mid-game. */
    if ((r = m3_CompileModule(mod))) return r;

    uint32_t memsize = 0;
    m3_GetMemory(g_rt, &memsize, 0);
    if (memsize != CART_WASM_MEMORY_PAGES * 65536u)
        return "cart must declare exactly one 64 KiB memory page";

    if ((r = m3_FindFunction(&g_fn_init, g_rt, "cart_v1_init"))) return "missing export cart_v1_init";
    if ((r = m3_FindFunction(&g_fn_update, g_rt, "cart_v1_update"))) return "missing export cart_v1_update";
    if (m3_FindFunction(&g_fn_audio, g_rt, "cart_v1_audio")) g_fn_audio = NULL;
    if (m3_FindFunction(&g_fn_audio_buf, g_rt, "cart_v1_audio_buf")) g_fn_audio_buf = NULL;
    return NULL;
}

const char *vm_init(void) {
    if (!g_fn_init) return "no cart loaded";
    const char *r = m3_CallV(g_fn_init);
    return r ? r : g_error;
}

const char *vm_update(void) {
    if (!g_fn_update) return "no cart loaded";
    const char *r = m3_CallV(g_fn_update);
    return r ? r : g_error;
}

const char *vm_last_error(void) { return g_error; }

int vm_flip_requested(void) { int f = g_flip; g_flip = 0; return f; }

void vm_unload(void) {
    if (g_native) g_native->set_audio_callback(NULL);
    if (g_rt) m3_FreeRuntime(g_rt);
    if (g_env) m3_FreeEnvironment(g_env);
    g_rt = NULL; g_env = NULL;
    g_fn_init = g_fn_update = g_fn_audio = g_fn_audio_buf = NULL;
    g_error = NULL; g_flip = 0;
}
