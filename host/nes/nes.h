/* nes.h - MadDeck's NES core: built to run iNES ROMs (Maddog Games' NES
 * releases and homebrew) on both the simulator and the RP2040.
 *
 * Unlike a cycle-stepped core, the PPU draws a whole scanline at a time, and
 * the APU uses integer math only (the Cortex-M0+ has no FPU). CPU writes to
 * PPU registers take effect from the next scanline, which is how mid-frame
 * splits (sprite-0 status bars) work. Derived from the NeonShore native
 * core by Maddog Games.
 *
 * Mappers: 0 (NROM), 1 (MMC1 incl. SxROM PRG-RAM), 2 (UxROM), 3 (CNROM).
 */
#ifndef MADDECK_NES_H
#define MADDECK_NES_H

#include <stdint.h>
#include <stddef.h>

#define NES_W 256
#define NES_H 240

/* NES controller bits, in the order the pad shifts them out */
enum {
    NES_A = 0x01, NES_B = 0x02, NES_SELECT = 0x04, NES_START = 0x08,
    NES_UP = 0x10, NES_DOWN = 0x20, NES_LEFT = 0x40, NES_RIGHT = 0x80
};

/* Called for each visible line with 256 NES colour indices (0-63). */
typedef void (*nes_line_cb_t)(int y, const uint8_t *colors);

/* `rom` is used in place and must outlive the session (it may sit in flash).
 * Returns NULL on success, else a reason ("unsupported mapper 4", ...). */
const char *nes_load(const uint8_t *rom, size_t size);
void        nes_reset(void);
void        nes_unload(void);     /* frees the core's ~27 KB of state */
int         nes_mapper(void);
int         nes_has_battery(void);

void nes_set_line_callback(nes_line_cb_t cb);
/* Emulate one video frame. With skip_render, lines are not drawn (sprite-0
 * hits are still detected), which saves most of the PPU time. */
void nes_run_frame(int skip_render);
void nes_set_pads(uint8_t p0, uint8_t p1);

/* Audio produced by the last nes_run_frame(): exactly NES_AUDIO_FRAMES_PER_FRAME
 * stereo frames at 44.1 kHz (the pitch is 0.2% sharp, inaudible, so it
 * locks to the console's 60 Hz). Interleaved L,R int16. */
#define NES_AUDIO_FRAMES_PER_FRAME 735
const int16_t *nes_audio(void);

/* Battery-backed PRG-RAM ($6000-$7FFF). */
uint8_t *nes_sram(void);
size_t   nes_sram_size(void);
int      nes_sram_dirty(void);   /* returns and clears the "written" flag */

/* The standard 2C02 palette as 0xRRGGBB. */
extern const uint32_t nes_palette_rgb[64];

#endif
