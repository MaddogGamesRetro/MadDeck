/* video.c - PicoDVI output. Core 1 owns TMDS encoding; core 0 just draws into
 * the framebuffer. RGB332 keeps the frame at 75 KB (16bpp would be 150 KB of
 * the RP2040's 264 KB and leave no room for the Wasm cart's 64 KB memory). */
#include "video.h"

#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "hardware/vreg.h"

#include "dvi.h"
#include "dvi_serialiser.h"
#include "common_dvi_pin_configs.h"

#include "board_pins.h"
#include "cart_v1.h"
#include "gfx.h"

#define DVI_TIMING dvi_timing_640x480p_60hz

static struct dvi_inst dvi0;
static fb_pixel_t framebuf[SCREEN_WIDTH * SCREEN_HEIGHT];
static volatile uint32_t frame_count;

/* Runs on core 1 (DMA IRQ) once per output line pair. */
static void __not_in_flash_func(scanline_callback)(void) {
    static uint scanline = 2; /* lines 0 and 1 were queued before start */
    uint32_t *bufptr;
    while (queue_try_remove_u32(&dvi0.q_colour_free, &bufptr))
        ;
    bufptr = (uint32_t *)&framebuf[SCREEN_WIDTH * scanline];
    queue_add_blocking_u32(&dvi0.q_colour_valid, &bufptr);
    if (++scanline == SCREEN_HEIGHT) {
        scanline = 0;
        frame_count++;
        __sev();
    }
}

static void core1_main(void) {
    flash_safe_execute_core_init();   /* lets core 0 pause us while it writes flash */
    dvi_register_irqs_this_core(&dvi0, DMA_IRQ_0);
    dvi_start(&dvi0);
    dvi_scanbuf_main_8bpp(&dvi0);
    __builtin_unreachable();
}

void video_init(void) {
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    sleep_ms(10);
    set_sys_clock_khz(DVI_TIMING.bit_clk_khz, true); /* 252 MHz */

    gfx_bind(framebuf);
    gfx_clear(0);

    dvi0.timing = &DVI_TIMING;
    dvi0.ser_cfg = MADDECK_DVI_CFG;
    dvi0.scanline_callback = scanline_callback;
    dvi_init(&dvi0, next_striped_spin_lock_num(), next_striped_spin_lock_num());

    uint32_t *bufptr = (uint32_t *)framebuf;
    queue_add_blocking_u32(&dvi0.q_colour_valid, &bufptr);
    bufptr = (uint32_t *)&framebuf[SCREEN_WIDTH];
    queue_add_blocking_u32(&dvi0.q_colour_valid, &bufptr);

    multicore_launch_core1(core1_main);
}

void video_wait_vsync(void) {
    uint32_t f = frame_count;
    while (frame_count == f) __wfe();
}

uint32_t video_frame_count(void) { return frame_count; }
