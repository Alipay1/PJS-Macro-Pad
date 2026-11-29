#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MP_IMAGE_ICON_SIZE 64
#define MP_IMAGE_MAX_FILE_BYTES (2 * 1024 * 1024)

typedef struct {
    uint8_t *rgba;
    uint16_t width;
    uint16_t height;
} mp_image_t;

/* Decodes PNG, JPEG, GIF (first frame), BMP or ICO and letterboxes it into a
 * 64x64 RGBA texture. The caller owns out->rgba after success. */
esp_err_t mp_image_decode_icon(const uint8_t *data, size_t length, mp_image_t *out,
                               char *error, size_t error_size);
esp_err_t mp_image_load_icon(const char *path, mp_image_t *out, char *error, size_t error_size);
void mp_image_free(mp_image_t *image);

#ifdef __cplusplus
}
#endif
