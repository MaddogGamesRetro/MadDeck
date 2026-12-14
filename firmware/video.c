/* video.c - PicoDVI output. Core 1 owns TMDS encoding; core 0 just draws into
 * the framebuffer. RGB332 keeps the frame at 75 KB (16bpp would be 150 KB of
 * the RP2040's 264 KB and leave no room for the Wasm cart's 64 KB memory).
 *
 * Core 1 must never wait for flash: everything it runs (this file's IRQ
 * callback, PicoDVI's encoder and IRQ handler, and the two interpolator
 * helpers below) lives in RAM, which tools/check_core1_ram.py verifies on
 * every build. That keeps the picture stable however hard core 0 uses the
 * XIP flash, and lets core 0 erase/program flash while video keeps running. */
#include "video.h"

#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "hardware/vreg.h"
#include "hardware/interp.h"
#include "hardware/structs/bus_ctrl.h"

#include "dvi.h"
#include "dvi_serialiser.h"
#include "common_dvi_pin_configs.h"

#include "board_pins.h"
#include "cart_v1.h"
#include "gfx.h"
#include "maddeck_crash.h"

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
    /* Never block in an IRQ: if the encoder thread is behind, drop this line
     * (it shows once as a red line) instead of deadlocking core 1. */
    queue_try_add_u32(&dvi0.q_colour_valid, &bufptr);
    if (++scanline == SCREEN_HEIGHT) {
        scanline = 0;
        frame_count++;
        __sev();
    }
}

/* PicoDVI's TMDS encoder saves/restores the interpolators every scanline;
 * the SDK versions live in flash. These RAM copies are linked in their place
 * (--wrap in CMakeLists.txt). */
void __not_in_flash_func(__wrap_interp_save)(interp_hw_t *interp, interp_hw_save_t *saver) {
    saver->accum[0] = interp->accum[0];
    saver->accum[1] = interp->accum[1];
    saver->base[0] = interp->base[0];
    saver->base[1] = interp->base[1];
    saver->base[2] = interp->base[2];
    saver->ctrl[0] = interp->ctrl[0];
    saver->ctrl[1] = interp->ctrl[1];
}

void __not_in_flash_func(__wrap_interp_restore)(interp_hw_t *interp, interp_hw_save_t *saver) {
    interp->accum[0] = saver->accum[0];
    interp->accum[1] = saver->accum[1];
    interp->base[0] = saver->base[0];
    interp->base[1] = saver->base[1];
    interp->base[2] = saver->base[2];
    interp->ctrl[0] = saver->ctrl[0];
    interp->ctrl[1] = saver->ctrl[1];
}

extern uint32_t __StackOneBottom, __StackOneTop;
#define STACK_PAINT 0xC0DEC0DEu

uint32_t video_core1_stack_used(void) {
    const uint32_t *p = &__StackOneBottom;
    while (p < &__StackOneTop && *p == STACK_PAINT) p++;
    return (uint32_t)((uintptr_t)&__StackOneTop - (uintptr_t)p);
}

uint32_t video_core1_stack_size(void) {
    return (uint32_t)((uintptr_t)&__StackOneTop - (uintptr_t)&__StackOneBottom);
}

static void core1_main(void) {
    dvi_register_irqs_this_core(&dvi0, DMA_IRQ_0);
    dvi_start(&dvi0);
    dvi_scanbuf_main_8bpp(&dvi0);
    __builtin_unreachable();
}

void video_init(void) {
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    sleep_ms(10);
    set_sys_clock_khz(DVI_TIMING.bit_clk_khz, true); /* 252 MHz */
    /* Core 1 wins bus contention, as in PicoDVI's own apps: TMDS encoding has
     * a hard deadline every scanline, core 0's work doesn't. */
    hw_set_bits(&bus_ctrl_hw->priority, BUSCTRL_BUS_PRIORITY_PROC1_BITS);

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

    for (uint32_t *p = &__StackOneBottom; p < &__StackOneTop; p++) *p = STACK_PAINT;
    multicore_launch_core1(core1_main);
}

void video_wait_vsync(void) {
    uint32_t f = frame_count, t0 = time_us_32();
    crash_activity(ACT_VSYNC);
    while (frame_count == f) {
        /* a frame takes 16.7 ms: half a second without one = core 1 died */
        if (time_us_32() - t0 > 500000) crash_now("VIDEO STOPPED", f, video_core1_stack_used());
        tight_loop_contents();
    }
}

uint32_t video_frame_count(void) { return frame_count; }
