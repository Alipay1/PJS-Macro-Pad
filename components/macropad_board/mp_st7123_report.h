/* The ST7123 wire layout is documented in esp-iot-solution's touch driver.
 * Only the validated startup descriptor determines an I2C read size. No
 * field from a live touch report can increase the transfer or array bounds. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#define MP_ST_SLOTS 10u
#define MP_ST_REPORT_BYTES 7u
static inline uint16_t mp_st_be16(const uint8_t *p) { return ((uint16_t)p[0] << 8) | p[1]; }
static inline bool mp_st_descriptor(const uint8_t limits[5], uint16_t width, uint16_t height)
{
    return mp_st_be16(limits) == width && mp_st_be16(limits+2) == height &&
           limits[4] >= 1 && limits[4] <= MP_ST_SLOTS;
}
static inline esp_err_t mp_st_first_contact(const uint8_t *data, size_t size, uint16_t width,
                                            uint16_t height, bool *down, uint16_t *x, uint16_t *y)
{
    *down = false; *x = *y = 0;
    if (!data || !size || size > MP_ST_SLOTS*MP_ST_REPORT_BYTES || size%MP_ST_REPORT_BYTES)
        return ESP_ERR_INVALID_SIZE;
    for (size_t i=0; i<size; i+=MP_ST_REPORT_BYTES) {
        if (!(data[i] & 0x80)) continue;
        uint16_t px = ((uint16_t)(data[i]&0x3f)<<8) | data[i+1], py = mp_st_be16(data+i+2);
        if (px >= width || py >= height) { *down = false; return ESP_ERR_INVALID_RESPONSE; }
        if (!*down) { *x=px; *y=py; *down=true; }
    }
    return ESP_OK;
}
