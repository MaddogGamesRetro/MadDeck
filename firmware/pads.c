/* pads.c - SNES/NES shift-register controllers sharing LATCH and CLOCK.
 *
 * SNES serial order is B Y Select Start Up Down Left Right A X L R, then four
 * always-high bits - exactly the cart_pad_button_t bit order. Lines are
 * active-low. An NES pad only has 8 bits; afterwards its 4021's serial input
 * is grounded, so bits 8-15 read as all "pressed" - that's how we detect it.
 * An empty port reads all-high via the pull-up = nothing pressed.
 *
 * USB controllers and keyboards (usb_pad.c) are merged in: player N's buttons
 * are SNES port N OR'd with USB pad N. */
#include "pads.h"
#include "usb_pad.h"
#include "maddeck_crash.h"
#include "pico/stdlib.h"
#include "board_pins.h"
#include "cart_v1.h"

static uint16_t state[2];

void pads_init(void) {
    gpio_init(MADDECK_PAD_PIN_LATCH);
    gpio_set_dir(MADDECK_PAD_PIN_LATCH, GPIO_OUT);
    gpio_put(MADDECK_PAD_PIN_LATCH, 0);
    gpio_init(MADDECK_PAD_PIN_CLOCK);
    gpio_set_dir(MADDECK_PAD_PIN_CLOCK, GPIO_OUT);
    gpio_put(MADDECK_PAD_PIN_CLOCK, 1);
    const uint data[2] = {MADDECK_PAD_PIN_DATA_P1, MADDECK_PAD_PIN_DATA_P2};
    for (int i = 0; i < 2; i++) {
        gpio_init(data[i]);
        gpio_set_dir(data[i], GPIO_IN);
        gpio_pull_up(data[i]);
    }
    usb_pad_init();
}

static uint16_t decode(uint16_t raw_pressed) {
    if ((raw_pressed & 0xFF00) == 0xFF00) {
        /* NES: A,B,Select,Start,Up,Down,Left,Right */
        uint16_t b = raw_pressed & 0x00FC;          /* Select..Right line up already */
        if (raw_pressed & 0x01) b |= PAD_A;
        if (raw_pressed & 0x02) b |= PAD_B;
        return b;
    }
    return raw_pressed & 0x0FFF;
}

void pads_poll(void) {
    crash_activity(ACT_USB);
    usb_pad_task();
    uint16_t raw[2] = {0, 0};
    gpio_put(MADDECK_PAD_PIN_LATCH, 1);
    busy_wait_us_32(12);
    gpio_put(MADDECK_PAD_PIN_LATCH, 0);
    busy_wait_us_32(6);
    for (int bit = 0; bit < 16; bit++) {
        if (!gpio_get(MADDECK_PAD_PIN_DATA_P1)) raw[0] |= (uint16_t)(1u << bit);
        if (!gpio_get(MADDECK_PAD_PIN_DATA_P2)) raw[1] |= (uint16_t)(1u << bit);
        gpio_put(MADDECK_PAD_PIN_CLOCK, 0);
        busy_wait_us_32(6);
        gpio_put(MADDECK_PAD_PIN_CLOCK, 1);
        busy_wait_us_32(6);
    }
    state[0] = decode(raw[0]);
    state[1] = decode(raw[1]);
}

uint16_t pads_get(int player) {
    return (player == 0 || player == 1) ? (uint16_t)(state[player] | usb_pad_get(player)) : 0;
}
