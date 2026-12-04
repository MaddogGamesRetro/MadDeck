#include "menu.h"
#include "gfx.h"
#include "cart_v1.h"
#include <string.h>

#define COL_BG0    RGB565(10, 8, 30)
#define COL_BG1    RGB565(40, 10, 70)
#define COL_TEXT   RGB565(230, 230, 255)
#define COL_DIM    RGB565(120, 110, 170)
#define COL_HI     RGB565(255, 60, 160)
#define COL_ACCENT RGB565(60, 230, 255)

#define LIST_Y     56
#define ROW_H      18
#define ROWS       8

void menu_reset(menu_t *m) {
    memset(m, 0, sizeof *m);
    m->prev_pad = 0xFFFF; /* ignore buttons held while booting */
    m->autoboot = -1;
}

void menu_sort(menu_t *m, int first) {
    for (int i = first + 1; i < m->count; i++) {      /* insertion sort, <= 64 entries */
        menu_entry_t e = m->entries[i];
        int j = i - 1;
        while (j >= first && strcmp(m->entries[j].title, e.title) > 0) {
            m->entries[j + 1] = m->entries[j];
            j--;
        }
        m->entries[j + 1] = e;
    }
}

int menu_arm_autoboot(menu_t *m, const char *last_path, int first) {
    int pick = -1;
    if (last_path && last_path[0])
        for (int i = first; i < m->count; i++)
            if (!strcmp(m->entries[i].path, last_path)) { pick = i; break; }
    if (pick < 0 && first < m->count) pick = first;
    m->autoboot = pick;
    m->countdown = pick >= 0 ? MENU_AUTOBOOT_FRAMES : 0;
    if (pick >= 0) m->cursor = pick;
    return pick;
}

static void draw_background(uint32_t frame) {
    for (int y = 0; y < SCREEN_HEIGHT; y += 4) {
        int t = y * 255 / SCREEN_HEIGHT;
        gfx_rect_fill(0, y, SCREEN_WIDTH, 4,
                      RGB565(10 + t / 8, 8 + t / 24, 30 + t / 5));
    }
    /* perspective grid scrolling toward the viewer */
    int horizon = 200;
    for (int i = 0; i < 6; i++) {
        int y = horizon + ((i * 8 + (int)(frame / 2) % 8) * (i + 1)) / 4;
        if (y < SCREEN_HEIGHT) gfx_rect_fill(0, y, SCREEN_WIDTH, 1, COL_BG1);
    }
    for (int x = -8; x <= 8; x++)
        for (int y = horizon; y < SCREEN_HEIGHT; y += 2)
            gfx_pset(160 + x * 20 * (y - horizon + 8) / 40, y, COL_BG1);
}

void menu_draw_message(const char *title, const char *line1, const char *line2) {
    gfx_clear(COL_BG0);
    gfx_text(16, 40, title ? title : "", COL_HI, 2);
    if (line1) gfx_text(16, 80, line1, COL_TEXT, 1);
    if (line2) gfx_text(16, 96, line2, COL_DIM, 1);
}

int menu_frame(menu_t *m, uint16_t pad) {
    uint16_t pressed = pad & (uint16_t)~m->prev_pad;
    m->prev_pad = pad;
    m->frame++;

    /* autoboot countdown: A/Start plays now, any other button opens the menu */
    if (m->countdown > 0) {
        if (pressed & (PAD_A | PAD_START)) { m->countdown = 0; return m->autoboot; }
        if (pressed) { m->countdown = 0; pressed = 0; }
        else if (--m->countdown == 0) return m->autoboot;
    }

    if (m->count > 0) {
        if (pressed & PAD_UP)   m->cursor = (m->cursor + m->count - 1) % m->count;
        if (pressed & PAD_DOWN) m->cursor = (m->cursor + 1) % m->count;
        if (pressed & PAD_LEFT) m->cursor = m->cursor >= ROWS ? m->cursor - ROWS : 0;
        if (pressed & PAD_RIGHT) m->cursor = m->cursor + ROWS < m->count ? m->cursor + ROWS : m->count - 1;
    }

    draw_background(m->frame);
    gfx_text(16, 14, "MADDECK", COL_ACCENT, 3);
    gfx_text(150, 28, "OPEN RETRO CONSOLE", COL_DIM, 1);
    gfx_rect_fill(16, 42, 288, 1, COL_HI);

    if (m->count == 0) {
        gfx_text(16, LIST_Y + 10, "NO CARTRIDGES FOUND", COL_TEXT, 1);
        gfx_text(16, LIST_Y + 26, "COPY GAMES TO /CARTS/ ON THE SD CARD", COL_DIM, 1);
    } else {
        int first = (m->cursor / ROWS) * ROWS;
        for (int i = 0; i < ROWS && first + i < m->count; i++) {
            const menu_entry_t *e = &m->entries[first + i];
            int y = LIST_Y + i * ROW_H;
            int sel = (first + i) == m->cursor;
            if (sel) {
                gfx_rect_fill(12, y - 4, 296, ROW_H - 2, COL_BG1);
                if ((m->frame / 16) & 1) gfx_text(16, y, ">", COL_HI, 1);
            }
            gfx_text(28, y, e->title, sel ? COL_TEXT : COL_DIM, 1);
            gfx_text(200, y, e->author, sel ? COL_ACCENT : COL_DIM, 1);
        }
        char pos[16];
        int n = m->cursor + 1, t = m->count, o = 0;
        char tmp[8]; int k = 0;
        do { tmp[k++] = (char)('0' + n % 10); n /= 10; } while (n);
        while (k) pos[o++] = tmp[--k];
        pos[o++] = '/';
        do { tmp[k++] = (char)('0' + t % 10); t /= 10; } while (t);
        while (k) pos[o++] = tmp[--k];
        pos[o] = 0;
        gfx_text(260, 200, pos, COL_DIM, 1);
    }
    if (m->countdown > 0) {
        char line[48] = "STARTING IN ";
        size_t o = strlen(line);
        line[o++] = (char)('1' + (m->countdown - 1) / 60);
        line[o] = 0;
        gfx_rect_fill(12, 192, 296, 36, COL_BG1);
        gfx_text(16, 196, line, COL_HI, 1);
        gfx_text(16, 208, m->entries[m->autoboot].title, COL_TEXT, 1);
        gfx_text(16, 220, "ANY BUTTON: MENU", COL_DIM, 1);
        return -1;
    }
    gfx_text(16, 200, m->status ? m->status : "A / START: PLAY", COL_TEXT, 1);
    gfx_text(16, 216, "HOLD SELECT+START IN GAME: MENU", COL_DIM, 1);

    if (m->count > 0 && (pressed & (PAD_A | PAD_START | PAD_B))) return m->cursor;
    return -1;
}
