#include "cart_format.h"
#include <string.h>

static const uint32_t crc_nibble[16] = {
    0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
    0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
    0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
};

uint32_t cart_crc32(uint32_t crc, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ crc_nibble[crc & 15];
        crc = (crc >> 4) ^ crc_nibble[crc & 15];
    }
    return ~crc;
}

static int range_ok(uint32_t off, uint32_t size, uint32_t file_size) {
    return off >= sizeof(cart_header_t) && off <= file_size && size <= file_size - off;
}

const char *cart_header_check(const cart_header_t *h, uint32_t file_size) {
    if (file_size < sizeof(cart_header_t)) return "file too small";
    if (memcmp(h->magic, CART_MAGIC, 4) != 0) return "bad magic";
    if (h->api_version != CART_API_VERSION) return "unsupported api_version";
    if (!(h->flags & CART_FLAG_WASM)) return "not a wasm cart";
    if (h->code_size == 0 || !range_ok(h->code_offset, h->code_size, file_size))
        return "code section out of range";
    if (h->asset_size && !range_ok(h->asset_offset, h->asset_size, file_size))
        return "asset section out of range";
    return NULL;
}

void cart_field_str(char *dst, size_t n, const char *field, size_t field_len) {
    size_t i = 0;
    for (; i + 1 < n && i < field_len && field[i]; i++) dst[i] = field[i];
    dst[i] = 0;
}

void cart_save_name(const cart_header_t *h, char *out, size_t n) {
    char title[sizeof(h->title) + 1];
    cart_field_str(title, sizeof title, h->title, sizeof h->title);
    size_t o = 0;
    for (size_t i = 0; title[i] && o + 5 < n; i++) {
        char c = title[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '-' || c == '_';
        out[o++] = ok ? c : '_';
    }
    if (o == 0 && n > 9) { memcpy(out, "untitled", 8); o = 8; }
    memcpy(out + o, ".sav", 5);
}

static const char *base_name(const char *path) {
    const char *b = path;
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') b = p + 1;
    return b;
}

int path_is_nes(const char *path) {
    size_t n = strlen(path);
    if (n < 4) return 0;
    const char *e = path + n - 4;
    return e[0] == '.' && (e[1] | 32) == 'n' && (e[2] | 32) == 'e' && (e[3] | 32) == 's';
}

void title_from_path(const char *path, char *out, size_t n) {
    const char *b = base_name(path);
    size_t len = strlen(b);
    const char *dot = strrchr(b, '.');
    if (dot) len = (size_t)(dot - b);
    size_t o = 0;
    for (size_t i = 0; i < len && o + 1 < n; i++) out[o++] = (b[i] == '_') ? ' ' : b[i];
    out[o] = 0;
}

void save_name_from_path(const char *path, char *out, size_t n) {
    char title[64];
    title_from_path(path, title, sizeof title);
    size_t o = 0;
    for (size_t i = 0; title[i] && o + 5 < n; i++) {
        char c = title[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '-' || c == '_';
        out[o++] = ok ? c : '_';
    }
    if (o == 0 && n > 9) { memcpy(out, "untitled", 8); o = 8; }
    memcpy(out + o, ".sav", 5);
}

static int ext_is(const char *path, const char *ext) {
    size_t n = strlen(path), e = strlen(ext);
    if (n < e) return 0;
    for (size_t i = 0; i < e; i++) {
        char c = path[n - e + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ext[i]) return 0;
    }
    return 1;
}

int rom_kind(const char *path) {
    if (ext_is(path, ".nes")) return ROM_NES;
    if (ext_is(path, ".sfc") || ext_is(path, ".smc")) return ROM_SNES;
    if (ext_is(path, ".md") || ext_is(path, ".gen") || ext_is(path, ".smd") || ext_is(path, ".bin"))
        return ROM_GENESIS;
    return ROM_NONE;
}

const char *rom_kind_name(int k) {
    return k == ROM_NES ? "NES" : k == ROM_SNES ? "SNES" : k == ROM_GENESIS ? "GENESIS" : "?";
}
