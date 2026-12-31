#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
/* ES8311 owners: ADC and DAC are independent BSP devices on shared I2S. */
esp_err_t mp_codec_open(bool input, unsigned sample_rate);
void mp_codec_close(bool input);
/* Gate RX DMA only; keep the shared codec and speaker clocks available. */
esp_err_t mp_codec_enable_input(bool enabled);
esp_err_t mp_codec_read(void *dst, size_t len);
esp_err_t mp_codec_write(void *src, size_t len);
