/* storage.c - FatFs access to /carts and /saves on the microSD card. */
#include "storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "cart_format.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "maddeck_crash.h"

static FATFS fs;
static bool mounted;
static FRESULT mount_result = FR_NOT_READY;
static char save_path[64];

bool storage_mount(void) {
    crash_activity(ACT_SD_MOUNT);
    if (mounted) f_unmount("");
    mount_result = f_mount(&fs, "", 1);
    mounted = mount_result == FR_OK;
    if (!mounted) printf("SD mount failed: FatFs error %d\n", (int)mount_result);
    return mounted;
}

const char *storage_mount_error(void) {
    switch (mount_result) {
    case FR_OK:            return NULL;
    case FR_NOT_READY:
    case FR_DISK_ERR:      return "NO SD CARD - INSERT ONE TO PLAY";
    case FR_NO_FILESYSTEM: return "SD CARD NOT FAT32/EXFAT - REFORMAT IT";
    default:               return "SD CARD ERROR - TRY ANOTHER CARD";
    }
}

bool storage_is_mounted(void) { return mounted; }

#define LAST_GAME_FILE "/saves/lastgame.txt"

void storage_set_last_game(const char *path) {
    if (!mounted) return;
    char old[100];
    if (storage_get_last_game(old, sizeof old) && !strcmp(old, path)) return; /* spare the card */
    f_mkdir("/saves");
    FIL f;
    UINT n;
    if (f_open(&f, LAST_GAME_FILE, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    f_write(&f, path, (UINT)strlen(path), &n);
    f_close(&f);
}

bool storage_get_last_game(char *path, uint32_t size) {
    path[0] = 0;
    if (!mounted) return false;
    FIL f;
    UINT n = 0;
    if (f_open(&f, LAST_GAME_FILE, FA_READ) != FR_OK) return false;
    f_read(&f, path, size - 1, &n);
    f_close(&f);
    path[n] = 0;
    path[strcspn(path, "\r\n")] = 0;
    return path[0] != 0;
}

/* Games are found in the card's root folder and in /carts (not in other
 * sub-folders), so copying a ROM straight onto a fresh card just works. */
static int scan_dir(menu_t *m, const char *dirpath) {
    DIR dir;
    FILINFO fi;
    int added = 0;
    if (f_opendir(&dir, dirpath) != FR_OK) return 0;
    const char *sep = strcmp(dirpath, "/") ? "/" : "";
    while (m->count < MENU_MAX_CARTS && f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
        if (fi.fname[0] == '.') continue;          /* macOS "._name" shadow files */
        size_t n = strlen(fi.fname);
        int is_cart = n > 5 && !strcasecmp(fi.fname + n - 5, ".cart");
        int rk = rom_kind(fi.fname);
        if (!is_cart && !rk) continue;
        menu_entry_t *e = &m->entries[m->count];
        if (snprintf(e->path, sizeof e->path, "%s%s%s", dirpath, sep, fi.fname) >= (int)sizeof e->path) continue;
        e->size = (uint32_t)fi.fsize;
        if (rk) {
            title_from_path(fi.fname, e->title, sizeof e->title);
            snprintf(e->author, sizeof e->author, "%s", rom_kind_name(rk));
            e->kind = rk == ROM_NES ? MENU_KIND_NES : rk == ROM_SNES ? MENU_KIND_SNES : MENU_KIND_GENESIS;
            m->count++; added++;
            continue;
        }
        FIL f;
        cart_header_t h;
        UINT got = 0;
        if (f_open(&f, e->path, FA_READ) != FR_OK) continue;
        f_read(&f, &h, sizeof h, &got);
        f_close(&f);
        if (got == sizeof h && !cart_header_check(&h, e->size)) {
            cart_field_str(e->title, sizeof e->title, h.title, sizeof h.title);
            cart_field_str(e->author, sizeof e->author, h.author, sizeof h.author);
            e->kind = MENU_KIND_CART;
            m->count++; added++;
        }
    }
    f_closedir(&dir);
    return added;
}

int storage_scan_carts(menu_t *m) {
    if (!mounted) return 0;
    crash_activity(ACT_SD_SCAN);
    int added = scan_dir(m, "/carts");
    added += scan_dir(m, "/");
    printf("SD: %d game(s) found\n", added);
    return added;
}

/* Carts run from the flash slot too (see storage_load_rom_to_flash): wasm3
 * reads the code in place, so an SD cart costs no RAM beyond what the
 * built-in cart needs. */
const uint8_t *storage_load_cart(const char *path, cart_header_t *hdr, const char **err) {
    uint32_t size = 0;
    const uint8_t *file = storage_load_rom_to_flash(path, &size, err);
    if (!file) return NULL;
    if (size < sizeof *hdr) { *err = "not a cart (too small)"; return NULL; }
    memcpy(hdr, file, sizeof *hdr);
    if ((*err = cart_header_check(hdr, size))) return NULL;
    if (cart_crc32(0, file + sizeof *hdr, size - sizeof *hdr) != hdr->crc32) {
        *err = "CRC mismatch (corrupt cart)";
        return NULL;
    }
    return file + hdr->code_offset;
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

/* ---- ROM slot in flash ------------------------------------------------------
 * Layout: the firmware owns the first 2 MB. At 2 MB sits one 4 KB tag sector
 * {magic, size, crc32}, then the ROM. The tag is written last, so a copy that
 * was interrupted is never trusted. */
#define ROM_SLOT_OFFSET   (2u * 1024 * 1024)
#define ROM_DATA_OFFSET   (ROM_SLOT_OFFSET + FLASH_SECTOR_SIZE)
#define ROM_MAX_BYTES     (PICO_FLASH_SIZE_BYTES - ROM_DATA_OFFSET)
#define ROM_TAG_MAGIC     0x4D44524Du /* "MRDM" */

typedef struct { uint32_t magic, size, crc; } rom_tag_t;

/* Core 1 (video) runs entirely from RAM (checked at build time by
 * tools/check_core1_ram.py), so it keeps running while flash is busy: only
 * core 0's interrupts (USB, audio DMA) pause for each 4 KB sector. Parking
 * core 1 instead (flash_safe_execute) would stall HDMI for every sector. */
static bool flash_sector(uint32_t offset, const uint8_t *data) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(offset, FLASH_SECTOR_SIZE);
    flash_range_program(offset, data, FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
    return true;
}

const uint8_t *storage_load_rom_to_flash(const char *path, uint32_t *size, const char **err) {
    extern char __flash_binary_end;
    if ((uintptr_t)&__flash_binary_end > XIP_BASE + ROM_SLOT_OFFSET) { *err = "firmware overlaps ROM slot"; return NULL; }
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) { *err = "cannot open ROM"; return NULL; }
    uint32_t n = (uint32_t)f_size(&f);
    if (n == 0 || n > ROM_MAX_BYTES) { f_close(&f); *err = "ROM too large"; return NULL; }

    uint8_t *buf = malloc(FLASH_SECTOR_SIZE);
    if (!buf) { f_close(&f); *err = "out of memory"; return NULL; }

    /* pass 1: CRC, to see whether the slot already holds this ROM */
    crash_activity(ACT_ROM_READ);
    uint32_t crc = 0, pos = 0;
    UINT got;
    while (pos < n) {
        if (f_read(&f, buf, FLASH_SECTOR_SIZE, &got) != FR_OK || got == 0) { *err = "read error"; goto fail; }
        watchdog_update();
        crc = cart_crc32(crc, buf, got);
        pos += got;
    }
    const rom_tag_t *tag = (const rom_tag_t *)(XIP_BASE + ROM_SLOT_OFFSET);
    const uint8_t *rom = (const uint8_t *)(XIP_BASE + ROM_DATA_OFFSET);
    if (!(tag->magic == ROM_TAG_MAGIC && tag->size == n && tag->crc == crc)) {
        /* pass 2: program it, sector by sector */
        printf("flashing ROM %s (%u bytes)\n", path, (unsigned)n);
        crash_activity(ACT_ROM_FLASH);
        if (f_lseek(&f, 0) != FR_OK) { *err = "read error"; goto fail; }
        for (pos = 0; pos < n; pos += FLASH_SECTOR_SIZE) {
            memset(buf, 0xFF, FLASH_SECTOR_SIZE);
            if (f_read(&f, buf, FLASH_SECTOR_SIZE, &got) != FR_OK) { *err = "read error"; goto fail; }
            if (!flash_sector(ROM_DATA_OFFSET + pos, buf)) { *err = "flash write failed"; goto fail; }
            watchdog_update();
        }
        if (cart_crc32(0, rom, n) != crc) { *err = "flash verify failed"; goto fail; }
        memset(buf, 0xFF, FLASH_SECTOR_SIZE);
        rom_tag_t t = {ROM_TAG_MAGIC, n, crc};
        memcpy(buf, &t, sizeof t);
        if (!flash_sector(ROM_SLOT_OFFSET, buf)) { *err = "flash write failed"; goto fail; }
    }
    free(buf);
    f_close(&f);
    *size = n;
    return rom;
fail:
    free(buf);
    f_close(&f);
    return NULL;
}
