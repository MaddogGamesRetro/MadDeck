#ifndef MADDECK_STORAGE_H
#define MADDECK_STORAGE_H
#include <stdbool.h>
#include <stdint.h>
#include "cart_v1.h"
#include "menu.h"

bool storage_mount(void);
/* Why the last mount failed, as a menu status line (NULL when mounted). */
const char *storage_mount_error(void);
/* Appends the games (.cart and ROMs) in the card root and /carts to the menu.
 * Returns how many were added. */
int  storage_scan_carts(menu_t *m);
/* Loads a cart's code section into a malloc'd buffer, verifying the CRC of the
 * whole file. Returns NULL and sets *err on failure. */
const uint8_t *storage_load_cart(const char *path, cart_header_t *hdr, const char **err);

/* Copies a ROM (.nes) into the spare QSPI flash after the firmware and
 * returns a pointer to it in XIP flash: NES ROMs are bigger than the RAM.
 * Skips the copy when the same file (by CRC) is already there. */
const uint8_t *storage_load_rom_to_flash(const char *path, uint32_t *size, const char **err);

/* Plug and play: remember the last game started from the card
 * (/saves/lastgame.txt) so power-on goes straight back to it. */
void storage_set_last_game(const char *path);
bool storage_get_last_game(char *path, uint32_t size);
bool storage_is_mounted(void);

/* Save slot for the running cart: /saves/<name>. */
void    storage_set_save_name(const char *name);
int32_t storage_save_read(uint32_t off, void *dst, uint32_t len);
int32_t storage_save_write(uint32_t off, const void *src, uint32_t len);

#endif
