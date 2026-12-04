/* menu.h - boot menu ("cartridge picker") shared by the simulator and firmware. */
#ifndef HOST_MENU_H
#define HOST_MENU_H

#include <stdint.h>

#define MENU_MAX_CARTS 64

enum { MENU_KIND_CART = 0, MENU_KIND_NES = 1, MENU_KIND_SNES = 2, MENU_KIND_GENESIS = 3 };

typedef struct {
    char title[25];
    char author[13];
    char path[96];
    uint32_t size;
    uint8_t kind;          /* MENU_KIND_* */
} menu_entry_t;

typedef struct {
    menu_entry_t entries[MENU_MAX_CARTS];
    int count;
    int cursor;
    uint16_t prev_pad;
    uint32_t frame;
    const char *status;   /* optional footer line, e.g. "NO SD CARD" */
    int autoboot;         /* entry started when the countdown ends, -1 = none */
    int countdown;        /* frames left; any button press cancels it */
} menu_t;

#define MENU_AUTOBOOT_FRAMES (3 * 60)   /* 3 s "STARTING ... IN 3" */

#ifdef __cplusplus
extern "C" {
#endif

void menu_reset(menu_t *m);
/* Advance one frame with the current P1 pad bits and draw into the bound
 * framebuffer. Returns the chosen entry index, or -1 while still browsing. */
int  menu_frame(menu_t *m, uint16_t pad);
/* Sort entries [first, count) by title, so the order doesn't depend on the
 * order files were copied to the card. */
void menu_sort(menu_t *m, int first);
/* Plug and play: arm a countdown that starts a game with no input.
 * Picks the entry whose path equals last_path (the last game played), else
 * the first entry at index >= first (skips e.g. the built-in game).
 * Returns the armed index, or -1 if there is nothing to start. */
int  menu_arm_autoboot(menu_t *m, const char *last_path, int first);
/* Full-screen message (errors, "loading..."). */
void menu_draw_message(const char *title, const char *line1, const char *line2);

#ifdef __cplusplus
}
#endif
#endif
