/* audio_i2s.c - ping-pong DMA from the audio ring into the I2S PIO program. */
#include "audio_i2s.h"

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/pio.h"

#include "audio_i2s.pio.h"
#include "board_pins.h"
#include "cart_v1.h"

#define DMA_FRAMES 256 /* 5.8 ms per half */

static uint32_t __scratch_y("maddeck_audio") dma_buf[2][DMA_FRAMES];   /* off main RAM: wasm3 needs it */
static int dma_chan = -1, playing;
static audio_ring_t *g_ring;

static void __not_in_flash_func(dma_irq)(void) {
    if (!dma_channel_get_irq1_status((uint)dma_chan)) return;
    dma_channel_acknowledge_irq1((uint)dma_chan);
    /* restart on the buffer filled last time, then refill the one just played */
    int next = playing ^ 1;
    dma_channel_set_read_addr((uint)dma_chan, dma_buf[next], true);
    audio_ring_pop(g_ring, dma_buf[playing], DMA_FRAMES);
    playing = next;
}

void audio_i2s_init(audio_ring_t *ring) {
    g_ring = ring;
    PIO pio = MADDECK_I2S_PIO;
    uint sm = pio_claim_unused_sm(pio, true);
    uint offset = pio_add_program(pio, &audio_i2s_program);
    audio_i2s_program_init(pio, sm, offset, MADDECK_I2S_PIN_DIN, MADDECK_I2S_PIN_BCK);

    /* 2 PIO cycles per bit, 32 bits per stereo frame */
    float div = (float)clock_get_hz(clk_sys) / (float)(AUDIO_SAMPLE_RATE * 32 * 2);
    pio_sm_set_clkdiv(pio, sm, div);

    dma_chan = dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config((uint)dma_chan);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, pio_get_dreq(pio, sm, true));
    dma_channel_configure((uint)dma_chan, &c, &pio->txf[sm], dma_buf[0], DMA_FRAMES, false);

    dma_channel_set_irq1_enabled((uint)dma_chan, true);
    irq_add_shared_handler(DMA_IRQ_1, dma_irq, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
    irq_set_enabled(DMA_IRQ_1, true);

    playing = 0;
    pio_sm_set_enabled(pio, sm, true);
    dma_channel_start((uint)dma_chan);
}
