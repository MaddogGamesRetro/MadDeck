/* vmtest - conformance cart: exercises the WebAssembly MVP features whose
 * native implementations differ most between CPUs (64-bit integer helpers on
 * the 32-bit M0+, soft-float, unaligned memory, indirect calls, recursion,
 * memory.grow, traps) plus every sys_v1 call. Each test folds its results
 * into a checksum; the checksums are written to the save slot, where
 * tools/cartcheck reads and prints them. Every host must print the same.
 *
 * Frame plan: 0 = CPU tests, 1..FRAMES-2 = sys_v1 / audio activity,
 * last frame = deliberate trap (integer divide by zero). */
#include "cart_v1.h"

#define FRAMES 120

static const sys_v1_api_t *sys;
static uint32_t results[16];
static int nresults, frame;

/* ---- helpers --------------------------------------------------------------*/

/* noinline: on the Cortex-M0+ wasm3 can't tail-call between instructions, so
 * a long straight-line run of Wasm code costs ~32 bytes of native stack per
 * instruction until the next branch or return. Short helpers keep it small;
 * `cartcheck` on the M0+ build reports what a cart needs (budget: 20 KB). */
#define NOINLINE __attribute__((noinline))
static NOINLINE uint32_t mix(uint32_t h, uint32_t v) {   /* FNV-1a over 4 bytes */
    for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFF; h *= 16777619u; }
    return h;
}
static NOINLINE uint32_t mix64(uint32_t h, uint64_t v) { return mix(mix(h, (uint32_t)v), (uint32_t)(v >> 32)); }

/* NaN bit patterns are the one thing Wasm lets CPUs choose, so canonicalise. */
static NOINLINE uint32_t f32bits(float f) {
    union { float f; uint32_t u; } c = {f};
    return (f != f) ? 0x7FC00000u : c.u;
}
static NOINLINE uint64_t f64bits(double d) {
    union { double d; uint64_t u; } c = {d};
    return (d != d) ? 0x7FF8000000000000ull : c.u;
}

/* volatile inputs keep clang from constant-folding the tests away */
static volatile uint32_t v32[] = {0, 1, 2, 3, 7, 31, 32, 33, 0x7FFFFFFF, 0x80000000u, 0xFFFFFFFFu, 0xDEADBEEFu, 12345678};
static volatile uint64_t v64[] = {0, 1, 3, 63, 64, 0x7FFFFFFFFFFFFFFFull, 0x8000000000000000ull,
                                  0xFFFFFFFFFFFFFFFFull, 0x0123456789ABCDEFull, 1000000007ull};
static volatile double vf[] = {0.0, -0.0, 1.0, -1.5, 2.5, 3.5, 0.1, 1e-310, 1e308, -7.25, 16777217.0, 2147483647.5};
#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- tests ----------------------------------------------------------------*/

static NOINLINE uint32_t t_i32(void) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < N(v32); i++)
        for (int j = 0; j < N(v32); j++) {
            uint32_t a = v32[i], b = v32[j];
            int32_t sa = (int32_t)a, sb = (int32_t)b;
            h = mix(h, a + b); h = mix(h, a - b); h = mix(h, a * b);
            h = mix(h, a << (b & 31)); h = mix(h, a >> (b & 31)); h = mix(h, (uint32_t)(sa >> (b & 31)));
            h = mix(h, __builtin_rotateleft32(a, b)); h = mix(h, __builtin_rotateright32(a, b));
            if (b) { h = mix(h, a / b); h = mix(h, a % b); }
            if (sb && !(sa == (int32_t)0x80000000 && sb == -1)) { h = mix(h, (uint32_t)(sa / sb)); h = mix(h, (uint32_t)(sa % sb)); }
            h = mix(h, (uint32_t)(sa < sb) | (uint32_t)(a < b) << 1);
        }
    for (int i = 0; i < N(v32); i++) {
        uint32_t a = v32[i];
        h = mix(h, a ? (uint32_t)__builtin_clz(a) : 32); h = mix(h, a ? (uint32_t)__builtin_ctz(a) : 32);
        h = mix(h, (uint32_t)__builtin_popcount(a));
        h = mix(h, (uint32_t)(int32_t)(int8_t)a); h = mix(h, (uint32_t)(int32_t)(int16_t)a);
    }
    return h;
}

static NOINLINE uint32_t t_i64(void) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < N(v64); i++)
        for (int j = 0; j < N(v64); j++) {
            uint64_t a = v64[i], b = v64[j];
            int64_t sa = (int64_t)a, sb = (int64_t)b;
            h = mix64(h, a + b); h = mix64(h, a - b); h = mix64(h, a * b);
            h = mix64(h, a << (b & 63)); h = mix64(h, a >> (b & 63)); h = mix64(h, (uint64_t)(sa >> (b & 63)));
            h = mix64(h, __builtin_rotateleft64(a, b));
            if (b) { h = mix64(h, a / b); h = mix64(h, a % b); }
            if (sb && !(sa == (int64_t)0x8000000000000000ull && sb == -1)) { h = mix64(h, (uint64_t)(sa / sb)); h = mix64(h, (uint64_t)(sa % sb)); }
            h = mix(h, (uint32_t)(sa < sb) | (uint32_t)(a < b) << 1);
        }
    for (int i = 0; i < N(v64); i++) {
        uint64_t a = v64[i];
        h = mix(h, a ? (uint32_t)__builtin_clzll(a) : 64); h = mix(h, a ? (uint32_t)__builtin_ctzll(a) : 64);
        h = mix(h, (uint32_t)__builtin_popcountll(a));
        h = mix64(h, (uint64_t)(int64_t)(int32_t)a); h = mix64(h, (uint64_t)(uint32_t)a);
    }
    return h;
}

static NOINLINE uint32_t t_float(void) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < N(vf); i++) {
        double a = vf[i];
        float fa = (float)a;
        h = mix(h, f32bits(fa));                                  /* f64 -> f32 rounding */
        h = mix64(h, f64bits(__builtin_sqrt(a < 0 ? -a : a)));
        h = mix(h, f32bits(__builtin_sqrtf(fa < 0 ? -fa : fa)));
        h = mix64(h, f64bits(__builtin_floor(a))); h = mix64(h, f64bits(__builtin_ceil(a)));
        h = mix64(h, f64bits(__builtin_trunc(a))); h = mix64(h, f64bits(__builtin_nearbyint(a)));
        h = mix(h, f32bits(__builtin_floorf(fa))); h = mix(h, f32bits(__builtin_nearbyintf(fa)));
        if (a > -2147483648.0 && a < 2147483648.0) h = mix(h, (uint32_t)(int32_t)a);   /* in-range truncation */
        for (int j = 0; j < N(vf); j++) {
            double b = vf[j];
            float fb = (float)b;
            h = mix64(h, f64bits(a + b)); h = mix64(h, f64bits(a - b));
            h = mix64(h, f64bits(a * b)); h = mix64(h, f64bits(a / b));
            h = mix(h, f32bits(fa + fb)); h = mix(h, f32bits(fa * fb)); h = mix(h, f32bits(fa / fb));
            h = mix64(h, f64bits(__builtin_wasm_min_f64(a, b))); h = mix64(h, f64bits(__builtin_wasm_max_f64(a, b)));
            h = mix64(h, f64bits(__builtin_copysign(a, b)));
            h = mix(h, (uint32_t)(a < b) | (uint32_t)(a == b) << 1 | (uint32_t)(fa <= fb) << 2);
        }
    }
    for (int i = 0; i < N(v32); i++) {                            /* int -> float rounding */
        h = mix(h, f32bits((float)v32[i])); h = mix(h, f32bits((float)(int32_t)v32[i]));
        h = mix64(h, f64bits((double)v32[i]));
    }
    for (int i = 0; i < N(v64); i++) {
        h = mix(h, f32bits((float)v64[i])); h = mix64(h, f64bits((double)(int64_t)v64[i]));
    }
    return h;
}

/* unaligned loads/stores of every width: legal in Wasm, a hard fault if a
 * host does them with plain LDR/STR on a Cortex-M0+ */
static uint8_t membuf[64];
static NOINLINE uint32_t t_memory(void) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 64; i++) membuf[i] = (uint8_t)(i * 37 + 11);
    for (int off = 0; off < 9; off++) {
        volatile uint8_t *p = membuf + off;
        h = mix(h, *(volatile uint16_t *)(p + 1)); h = mix(h, (uint32_t)*(volatile int16_t *)(p + 3));
        h = mix(h, *(volatile uint32_t *)(p + 1)); h = mix64(h, *(volatile uint64_t *)(p + 3));
        h = mix(h, (uint32_t)*(volatile int8_t *)(p + 5));
        *(volatile uint32_t *)(p + 7) = 0xA5A55A5Au ^ (uint32_t)off;
        *(volatile uint64_t *)(p + 13) = 0x1122334455667788ull + (uint64_t)off;
        *(volatile uint16_t *)(p + 21) = (uint16_t)(0xBEEF + off);
        *(volatile double *)(p + 25) = 1.0 / (off + 3);
        h = mix64(h, f64bits(*(volatile double *)(p + 25)));
    }
    for (int i = 0; i < 64; i++) h = mix(h, membuf[i]);
    /* memory.size / memory.grow: carts have exactly one page that can't grow */
    h = mix(h, (uint32_t)__builtin_wasm_memory_size(0));
    h = mix(h, (uint32_t)__builtin_wasm_memory_grow(0, 1));       /* must be -1 */
    h = mix(h, (uint32_t)__builtin_wasm_memory_size(0));
    return h;
}

typedef uint32_t (*op_fn)(uint32_t, uint32_t);
static uint32_t op_add(uint32_t a, uint32_t b) { return a + b; }
static uint32_t op_xor(uint32_t a, uint32_t b) { return a ^ b; }
static uint32_t op_mul(uint32_t a, uint32_t b) { return a * b + 1; }
static uint32_t op_rot(uint32_t a, uint32_t b) { return __builtin_rotateleft32(a, b & 31) - b; }
static op_fn const ops[] = {op_add, op_xor, op_mul, op_rot};

static uint32_t ackermann(uint32_t m, uint32_t n) {   /* deep, irregular recursion */
    if (m == 0) return n + 1;
    if (n == 0) return ackermann(m - 1, 1);
    return ackermann(m - 1, ackermann(m, n - 1));
}
static uint32_t depth(uint32_t n, uint32_t acc) { return n ? depth(n - 1, acc * 31 + n) + 1 : acc; }

static NOINLINE uint32_t t_calls(void) {
    uint32_t h = 2166136261u, x = 1;
    for (uint32_t i = 0; i < 400; i++) { x = ops[(x ^ i) & 3](x, i); h = mix(h, x); }   /* call_indirect */
    h = mix(h, ackermann(1, 4));
    h = mix(h, ackermann(2, 3));   /* recursion ~11 deep, irregular */
    h = mix(h, depth(40, 7));
    return h;
}

/* ---- sys_v1 ---------------------------------------------------------------*/

static uint16_t sprite[8 * 8];
static uint32_t synth_phase, synth_seed = 1;
static int16_t synth_buf[2 * 64];

static void audio_cb(int16_t *out, size_t frames) {
    for (size_t i = 0; i < frames; i++) {
        synth_phase += 440u * 97391u;                  /* ~440 Hz square + noise */
        synth_seed = synth_seed * 1103515245u + 12345u;
        int16_t s = (int16_t)(((synth_phase >> 31) ? 3000 : -3000) + (int16_t)((synth_seed >> 20) & 0x1FF));
        out[i * 2] = s;
        out[i * 2 + 1] = (int16_t)(s / 2);
    }
}

void cart_init(const sys_v1_api_t *s) {
    sys = s;
    results[nresults++] = t_i32();
    results[nresults++] = t_i64();
    results[nresults++] = t_float();
    results[nresults++] = t_memory();
    results[nresults++] = t_calls();
    for (int i = 0; i < 64; i++) sprite[i] = (uint16_t)(i * 1031u);
    sys->set_audio_callback(audio_cb);
    (void)synth_buf;
}

void cart_update(void) {
    static uint32_t sys_hash = 2166136261u;
    uint32_t r = sys->rand32(), t = sys->ticks_ms();
    uint16_t p = sys->pad(0) ^ (uint16_t)(sys->pad(1) << 1);
    sys_hash = mix(mix(mix(sys_hash, r), t), p);

    sys->clear((uint16_t)(frame * 523u));
    sys->rect_fill((int16_t)((r & 255) - 40), (int16_t)((r >> 8) % 260 - 10), 90, 30, (uint16_t)r);
    for (int i = 0; i < 16; i++) sys->pset((int16_t)(i * 21 - 5), (int16_t)(frame * 2 + i), (uint16_t)(0xF800 >> (i & 7)));
    sys->blit(sprite, (int16_t)(frame * 3 - 4), 100, 8, 8, 0x0000, (uint8_t)(frame & 3));
    sys->blit(sprite, 316, 236, 8, 8, 0xFFFF, 0);       /* clipped at the corner */

    if (frame == 30) {
        int32_t big = sys->save_write(MAX_SAVE_BYTES - 2, &sys_hash, 4);   /* past the end: -1 */
        sys_hash = mix(sys_hash, (uint32_t)big);
    }
    if (frame == FRAMES - 2) {
        results[nresults++] = sys_hash;
        uint32_t blk[18] = {0x54534D56u /* "VMST" */, (uint32_t)nresults};
        for (int i = 0; i < nresults; i++) blk[2 + i] = results[i];
        sys->save_write(0, blk, (uint32_t)(2 + nresults) * 4);
        uint32_t back[18] = {0};
        int32_t n = sys->save_read(0, back, sizeof back);
        sys->rect_fill(0, 0, (int16_t)n, 4, (uint16_t)back[2]);
    }
    if (frame == FRAMES - 1) {
        volatile int zero = 0;
        sys->pset(0, 0, (uint16_t)(100 / zero));    /* must trap identically everywhere */
    }
    sys->flip();
    frame++;
}
