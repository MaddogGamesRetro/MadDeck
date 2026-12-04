/* hw_config.c - SD card wiring for carlk3's no-OS-FatFS-SD-SDIO-SPI-RPi-Pico. */
#include "hw_config.h"
#include "board_pins.h"

static spi_t sd_spi = {
    .hw_inst = MADDECK_SD_SPI,
    .sck_gpio = MADDECK_SD_PIN_SCK,
    .mosi_gpio = MADDECK_SD_PIN_MOSI,
    .miso_gpio = MADDECK_SD_PIN_MISO,
    .baud_rate = MADDECK_SD_BAUD,
};

static sd_spi_if_t sd_spi_if = {
    .spi = &sd_spi,
    .ss_gpio = MADDECK_SD_PIN_CS,
};

static sd_card_t sd_card = {
    .type = SD_IF_SPI,
    .spi_if_p = &sd_spi_if,
};

size_t sd_get_num(void) { return 1; }

sd_card_t *sd_get_by_num(size_t num) { return num == 0 ? &sd_card : NULL; }
