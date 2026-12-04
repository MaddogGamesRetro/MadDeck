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
} menu_t;

#ifdef __cplusplus
extern "C" {
#endif

void menu_reset(menu_t *m);
/* Advance one frame with the current P1 pad bits and draw into the bound
 * framebuffer. Returns the chosen entry index, or -1 while still browsing. */
int  menu_frame(menu_t *m, uint16_t pad);
/* Full-screen message (errors, "loading..."). */
void menu_draw_message(const char *title, const char *line1, const char *line2);

#ifdef __cplusplus
}
#endif
#endif
