/* storage.c - FatFs access to /carts and /saves on the microSD card. */
#include "storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "cart_format.h"

static FATFS fs;
static bool mounted;
static char save_path[64];

bool storage_mount(void) {
    mounted = f_mount(&fs, "", 1) == FR_OK;
    return mounted;
}

int storage_scan_carts(menu_t *m) {
    if (!mounted) return 0;
    DIR dir;
    FILINFO fi;
    int added = 0;
    if (f_findfirst(&dir, &fi, "/carts", "*.cart") != FR_OK) return 0;
    while (fi.fname[0] && m->count < MENU_MAX_CARTS) {
        menu_entry_t *e = &m->entries[m->count];
        snprintf(e->path, sizeof e->path, "/carts/%s", fi.fname);
        FIL f;
        cart_header_t h;
        UINT got = 0;
        if (f_open(&f, e->path, FA_READ) == FR_OK) {
            f_read(&f, &h, sizeof h, &got);
            e->size = (uint32_t)f_size(&f);
            f_close(&f);
            if (got == sizeof h && !cart_header_check(&h, e->size)) {
                cart_field_str(e->title, sizeof e->title, h.title, sizeof h.title);
                cart_field_str(e->author, sizeof e->author, h.author, sizeof h.author);
                m->count++;
                added++;
            }
        }
        if (f_findnext(&dir, &fi) != FR_OK) break;
    }
    f_closedir(&dir);
    return added;
}

uint8_t *storage_load_cart(const char *path, cart_header_t *hdr, const char **err) {
    FIL f;
    UINT got = 0;
    if (f_open(&f, path, FA_READ) != FR_OK) { *err = "cannot open cart"; return NULL; }
    uint32_t size = (uint32_t)f_size(&f);
    if (f_read(&f, hdr, sizeof *hdr, &got) != FR_OK || got != sizeof *hdr) {
        f_close(&f); *err = "read error"; return NULL;
    }
    if ((*err = cart_header_check(hdr, size))) { f_close(&f); return NULL; }

    uint8_t *code = malloc(hdr->code_size);
    if (!code) { f_close(&f); *err = "cart too large for RAM"; return NULL; }

    /* Stream the rest of the file once: CRC everything, keep the code range. */
    static uint8_t chunk[512];
    uint32_t pos = sizeof *hdr, crc = 0;
    const uint32_t c0 = hdr->code_offset, c1 = hdr->code_offset + hdr->code_size;
    while (pos < size) {
        UINT want = (size - pos) > sizeof chunk ? sizeof chunk : (UINT)(size - pos);
        if (f_read(&f, chunk, want, &got) != FR_OK || got != want) {
            free(code); f_close(&f); *err = "read error"; return NULL;
        }
        crc = cart_crc32(crc, chunk, got);
        uint32_t lo = pos > c0 ? pos : c0, hi = (pos + got) < c1 ? (pos + got) : c1;
        if (lo < hi) memcpy(code + (lo - c0), chunk + (lo - pos), hi - lo);
        pos += got;
    }
    f_close(&f);
    if (crc != hdr->crc32) { free(code); *err = "CRC mismatch (corrupt cart)"; return NULL; }
    return code;
}

void storage_set_save_name(const char *name) {
    snprintf(save_path, sizeof save_path, "/saves/%s", name);
}

int32_t storage_save_read(uint32_t off, void *dst, uint32_t len) {
    if ((uint64_t)off + len > MAX_SAVE_BYTES) return -1;
    if (!mounted) return -1;
    FIL f;
    UINT got = 0;
    if (f_open(&f, save_path, FA_READ) != FR_OK) return 0; /* no save yet */
    FRESULT r = f_lseek(&f, off);
    if (r == FR_OK && off < f_size(&f)) r = f_read(&f, dst, len, &got);
    f_close(&f);
    return r == FR_OK ? (int32_t)got : -1;
}

int32_t storage_save_write(uint32_t off, const void *src, uint32_t len) {
    if ((uint64_t)off + len > MAX_SAVE_BYTES) return -1;
    if (!mounted) return -1;
    f_mkdir("/saves");
    FIL f;
    UINT put = 0;
    if (f_open(&f, save_path, FA_WRITE | FA_OPEN_ALWAYS) != FR_OK) return -1;
    FRESULT r = f_lseek(&f, off); /* extends the file if needed */
    if (r == FR_OK) r = f_write(&f, src, len, &put);
    if (f_close(&f) != FR_OK) r = FR_DISK_ERR;
    return r == FR_OK ? (int32_t)put : -1;
}
