/* cart_format.h - .cart header validation and CRC32 shared by every host. */
#ifndef HOST_CART_FORMAT_H
#define HOST_CART_FORMAT_H

#include <stdint.h>
#include <stddef.h>
#include "cart_v1.h"

#ifdef __cplusplus
extern "C" {
#endif

/* zlib-compatible CRC32. Start with crc = 0 and feed chunks incrementally. */
uint32_t cart_crc32(uint32_t crc, const void *data, size_t len);

/* Validate a header against the total file size. Returns NULL if the header is
 * usable, else a short human-readable reason. Does not check the CRC. */
const char *cart_header_check(const cart_header_t *h, uint32_t file_size);

/* Copy a header string field into a NUL-terminated buffer of size n. */
void cart_field_str(char *dst, size_t n, const char *field, size_t field_len);

/* Build "<sanitized title>.sav" into out (at least 32 bytes). */
void cart_save_name(const cart_header_t *h, char *out, size_t n);

/* ROM files the console recognises besides .cart */
enum { ROM_NONE = 0, ROM_NES, ROM_SNES, ROM_GENESIS };
/* By extension: .nes / .sfc .smc / .md .gen .smd .bin */
int rom_kind(const char *path);
const char *rom_kind_name(int kind);   /* "NES", "SNES", "GENESIS" */

/* True if `path` ends in .nes (case-insensitive). */
int  path_is_nes(const char *path);
/* "<sanitized file name without extension>.sav" for ROMs, which have no header title. */
void save_name_from_path(const char *path, char *out, size_t n);
/* Menu title for a ROM: file name without directory or extension. */
void title_from_path(const char *path, char *out, size_t n);

#ifdef __cplusplus
}
#endif
#endif
