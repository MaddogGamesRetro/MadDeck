#ifndef CART_V1_H
#define CART_V1_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * FROZEN CONSOLE SPECIFICATION - API VERSION 1
 * Target Display: 320x240 @ 60Hz (RGB565)
 * Audio Output:   44.1 kHz Stereo PCM (I2S)
 * Compatibility:  Permanent forward-compatibility guarantee across all future
 *                 hardware revisions (RP2040, RP2350, ARM/x86 Linux).
 *
 * See docs/cart_format.md for the normative description of the .cart file and
 * the WebAssembly ABI that carries this API across the sandbox boundary.
 * ============================================================================ */

#define CART_MAGIC          "CART"
#define CART_API_VERSION    1
#define SCREEN_WIDTH        320
#define SCREEN_HEIGHT       240
#define TARGET_FPS          60
#define AUDIO_SAMPLE_RATE   44100
#define AUDIO_FRAMES_PER_TICK (AUDIO_SAMPLE_RATE / TARGET_FPS) /* = 735 */
#define MAX_PLAYERS         2
#define MAX_SAVE_BYTES      (32 * 1024) /* 32 KB per cartridge save slot */

/* WebAssembly carts: exactly one 64 KiB linear-memory page (fits RP2040 RAM). */
#define CART_WASM_MEMORY_PAGES 1

/* Standardized 16-bit SNES/NES-compatible controller bitmask */
typedef enum {
    PAD_B      = (1 << 0),
    PAD_Y      = (1 << 1),
    PAD_SELECT = (1 << 2),
    PAD_START  = (1 << 3),
    PAD_UP     = (1 << 4),
    PAD_DOWN   = (1 << 5),
    PAD_LEFT   = (1 << 6),
    PAD_RIGHT  = (1 << 7),
    PAD_A      = (1 << 8),
    PAD_X      = (1 << 9),
    PAD_L      = (1 << 10),
    PAD_R      = (1 << 11)
} cart_pad_button_t;

/* Sprite flip/rotation flags */
typedef enum {
    BLIT_NONE   = 0,
    BLIT_FLIP_H = (1 << 0),
    BLIT_FLIP_V = (1 << 1)
} cart_blit_flags_t;

/* Header flags */
#define CART_FLAG_WASM      (1u << 0)  /* payload is a WebAssembly (MVP) module */

/* Fixed 64-byte Cartridge File Header (.cart) - Little Endian */
#pragma pack(push, 1)
typedef struct {
    char     magic[4];          /* Must be "CART" */
    uint16_t api_version;       /* Must be 1 */
    uint16_t flags;             /* Bit 0: 1 = Wasm bytecode, 0 = Native/Bytecode */
    char     title[24];         /* Null-terminated ASCII/UTF-8 game title */
    char     author[12];        /* Null-terminated creator name */
    uint32_t code_offset;       /* Byte offset to executable payload */
    uint32_t code_size;         /* Byte length of executable payload */
    uint32_t asset_offset;      /* Byte offset to read-only sprite/map/sfx blob */
    uint32_t asset_size;        /* Byte length of asset blob (0 = none) */
    uint32_t crc32;             /* CRC32 (zlib) of every byte after the header */
} cart_header_t;
#pragma pack(pop)

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(cart_header_t) == 64, "cart_header_t must be exactly 64 bytes");
#elif defined(__cplusplus) && __cplusplus >= 201103L
static_assert(sizeof(cart_header_t) == 64, "cart_header_t must be exactly 64 bytes");
#endif

/* Audio callback signature for 44.1 kHz interleaved stereo int16 samples.
 * Called by the console between cart_update() calls (never concurrently with
 * game code), typically once per frame for AUDIO_FRAMES_PER_TICK frames. */
typedef void (*cart_audio_cb_t)(int16_t *stereo_buffer, size_t frame_count);

/* ============================================================================
 * FROZEN HARDWARE ABSTRACTION LAYER (sys_v1)
 * Games call ONLY these functions. Never access raw hardware registers.
 * ============================================================================ */
typedef struct {
    /* Graphics (320x240 RGB565). Drawing is clipped to the screen. */
    void     (*clear)(uint16_t rgb565);
    void     (*pset)(int16_t x, int16_t y, uint16_t rgb565);
    void     (*rect_fill)(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t rgb565);
    void     (*blit)(const uint16_t *pixels, int16_t x, int16_t y,
                     int16_t w, int16_t h, uint16_t transparent_key, uint8_t flags);
    void     (*flip)(void); /* Marks the frame complete; console presents at 60 Hz */

    /* Input */
    uint16_t (*pad)(uint8_t player_idx); /* 0 = Player 1, 1 = Player 2 */

    /* Audio */
    void     (*set_audio_callback)(cart_audio_cb_t cb); /* NULL = silence */

    /* Timing & Random */
    uint32_t (*ticks_ms)(void);  /* milliseconds since the cart started */
    uint32_t (*rand32)(void);

    /* Persistent Save Storage (/saves/<title>.sav on SD card).
     * Return bytes transferred, or -1 if offset+len exceeds MAX_SAVE_BYTES
     * or the medium failed. Reading past the end of the file yields fewer
     * bytes (0 for a fresh cart). */
    int32_t  (*save_read)(uint32_t offset, void *dst, uint32_t len);
    int32_t  (*save_write)(uint32_t offset, const void *src, uint32_t len);
} sys_v1_api_t;

/* Entry point implemented by every game cartridge */
void cart_init(const sys_v1_api_t *sys);
void cart_update(void); /* Called strictly 60 times per second */

#ifdef __cplusplus
}
#endif

#endif /* CART_V1_H */
