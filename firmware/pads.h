#ifndef MADDECK_PADS_H
#define MADDECK_PADS_H
#include <stdint.h>

void pads_init(void);
/* Latches and reads both controller ports (~200 us). Call once per frame. */
void pads_poll(void);
/* cart_pad_button_t bits for player 0/1. NES pads are auto-detected and their
 * A/B are mapped to the SNES A/B positions. */
uint16_t pads_get(int player);

#endif
