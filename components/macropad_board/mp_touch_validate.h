/* Treat corrupt I2C data as a cancelled contact, never clamp it onto a key.
 * Do not resume the same finger until the controller reports a clean lift. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
static inline esp_err_t mp_touch_validate(esp_err_t io, bool contact, uint16_t x, uint16_t y,
                                         uint16_t width, uint16_t height, bool *wait_lift)
{
    if (io != ESP_OK) { *wait_lift = true; return io; }
    if (!contact) { *wait_lift = false; return ESP_OK; }
    if (x >= width || y >= height) *wait_lift = true;
    return *wait_lift ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
}
