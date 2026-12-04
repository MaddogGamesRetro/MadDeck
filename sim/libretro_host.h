/* libretro_host.h - runs SNES / Sega Genesis ROMs in the simulator (and any
 * Linux build of the console) through an open-source libretro core loaded
 * at runtime. The RP2040 can't emulate 16-bit consoles; see README. */
#ifndef SIM_LIBRETRO_HOST_H
#define SIM_LIBRETRO_HOST_H

#include <stdint.h>

#include "cart_format.h"   /* rom_kind() */

/* core_path: explicit core .so, or NULL to search the usual libretro
 * directories (see README). pads points at the console's 2 pad words. */
const char    *lr_start(const char *rom_path, const char *core_path, const char *save_path,
                        const uint16_t *pads);
/* One 60 Hz frame: draws into the bound framebuffer, returns 735 stereo frames. */
const int16_t *lr_frame(void);
void           lr_stop(void);      /* writes SRAM back to save_path */
const char    *lr_core_name(void);

#endif
