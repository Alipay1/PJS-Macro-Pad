#include "mp_image.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp_config_store.h"
#include "mp_mem.h"
#include "stb_image.h"

#define MP_IMAGE_MAX_PIXELS (4 * 1024 * 1024)

static uint16_t read_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void write_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static void set_error(char *error, size_t size, const char *message)
{
    if (error != NULL && size != 0) {
        snprintf(error, size, "%s", message != NULL ? message : "image decode failed");
    }
}

static esp_err_t resize_icon(stbi_uc *source, int width, int height, mp_image_t *out)
{
    if (width <= 0 || height <= 0) {
        stbi_image_free(source);
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t *rgba = mp_calloc(MP_IMAGE_ICON_SIZE * MP_IMAGE_ICON_SIZE, 4);
    if (rgba == NULL) {
        stbi_image_free(source);
        return ESP_ERR_NO_MEM;
    }
    int target_w, target_h;
    if (width >= height) {
        target_w = MP_IMAGE_ICON_SIZE;
        target_h = (height * MP_IMAGE_ICON_SIZE + width / 2) / width;
    } else {
        target_h = MP_IMAGE_ICON_SIZE;
        target_w = (width * MP_IMAGE_ICON_SIZE + height / 2) / height;
    }
    if (target_w < 1) target_w = 1;
    if (target_h < 1) target_h = 1;
    int left = (MP_IMAGE_ICON_SIZE - target_w) / 2;
    int top = (MP_IMAGE_ICON_SIZE - target_h) / 2;
    for (int y = 0; y < target_h; y++) {
        float sy = ((float)y + 0.5f) * height / target_h - 0.5f;
        if (sy < 0) sy = 0;
        int y0 = (int)sy;
        float fy = sy - y0;
        int y1 = y0 + 1 < height ? y0 + 1 : y0;
        for (int x = 0; x < target_w; x++) {
            float sx = ((float)x + 0.5f) * width / target_w - 0.5f;
            if (sx < 0) sx = 0;
            int x0 = (int)sx;
            float fx = sx - x0;
            int x1 = x0 + 1 < width ? x0 + 1 : x0;
            const stbi_uc *p00 = source + ((size_t)y0 * width + x0) * 4;
            const stbi_uc *p01 = source + ((size_t)y0 * width + x1) * 4;
            const stbi_uc *p10 = source + ((size_t)y1 * width + x0) * 4;
            const stbi_uc *p11 = source + ((size_t)y1 * width + x1) * 4;
            uint8_t *dst = rgba + ((size_t)(y + top) * MP_IMAGE_ICON_SIZE + x + left) * 4;
            for (int channel = 0; channel < 4; channel++) {
                float a = p00[channel] + (p01[channel] - p00[channel]) * fx;
                float b = p10[channel] + (p11[channel] - p10[channel]) * fx;
                int value = (int)(a + (b - a) * fy + 0.5f);
                dst[channel] = (uint8_t)(value < 0 ? 0 : value > 255 ? 255 : value);
            }
        }
    }
    stbi_image_free(source);
    out->rgba = rgba;
    out->width = MP_IMAGE_ICON_SIZE;
    out->height = MP_IMAGE_ICON_SIZE;
    return ESP_OK;
}

static esp_err_t decode_memory(const uint8_t *data, size_t length, mp_image_t *out,
                               char *error, size_t error_size)
{
    if (length == 0 || length > MP_IMAGE_MAX_FILE_BYTES || length > 0x7FFFFFFF) {
        set_error(error, error_size, "image is empty or too large");
        return ESP_ERR_INVALID_SIZE;
    }
    int width = 0, height = 0, channels = 0;
    if (!stbi_info_from_memory(data, (int)length, &width, &height, &channels)) {
        set_error(error, error_size, stbi_failure_reason());
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (width <= 0 || height <= 0 || (int64_t)width * height > MP_IMAGE_MAX_PIXELS) {
        set_error(error, error_size, "image dimensions exceed the icon decoder limit");
        return ESP_ERR_INVALID_SIZE;
    }
    stbi_uc *source = stbi_load_from_memory(data, (int)length, &width, &height, &channels, 4);
    if (source == NULL) {
        set_error(error, error_size, stbi_failure_reason());
        return ESP_ERR_INVALID_ARG;
    }
    return resize_icon(source, width, height, out);
}

static esp_err_t decode_ico(const uint8_t *data, size_t length, mp_image_t *out,
                            char *error, size_t error_size)
{
    if (length < 22 || read_u16(data) != 0 || read_u16(data + 2) != 1) {
        return ESP_ERR_INVALID_ARG;
    }
    uint16_t count = read_u16(data + 4);
    int best = -1;
    uint32_t best_area = 0;
    unsigned best_bpp = 0;
    for (uint16_t i = 0; i < count; i++) {
        size_t at = 6 + (size_t)i * 16;
        if (at + 16 > length) {
            break;
        }
        unsigned width = data[at] != 0 ? data[at] : 256;
        unsigned height = data[at + 1] != 0 ? data[at + 1] : 256;
        uint32_t area = width * height;
        unsigned bpp = read_u16(data + at + 6);
        if (area > best_area || (area == best_area && bpp > best_bpp)) {
            best = (int)i;
            best_area = area;
            best_bpp = bpp;
        }
    }
    if (best < 0) {
        set_error(error, error_size, "ICO has no readable image directory");
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t *entry = data + 6 + (size_t)best * 16;
    uint32_t image_size = read_u32(entry + 8);
    uint32_t offset = read_u32(entry + 12);
    if (offset > length || image_size > length - offset || image_size < 16) {
        set_error(error, error_size, "ICO image data is truncated");
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t *image = data + offset;
    static const uint8_t png_magic[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (image_size >= sizeof(png_magic) && memcmp(image, png_magic, sizeof(png_magic)) == 0) {
        return decode_memory(image, image_size, out, error, error_size);
    }

    if (image_size < 40) {
        set_error(error, error_size, "ICO bitmap header is truncated");
        return ESP_ERR_INVALID_SIZE;
    }
    uint32_t header_size = read_u32(image);
    uint32_t dib_height = read_u32(image + 8);
    uint16_t bpp = read_u16(image + 14);
    uint32_t compression = read_u32(image + 16);
    if (header_size < 40 || header_size > image_size || dib_height < 2 ||
        (compression != 0 && compression != 3)) {
        set_error(error, error_size, "unsupported ICO bitmap header");
        return ESP_ERR_NOT_SUPPORTED;
    }
    uint32_t colors = read_u32(image + 32);
    if (bpp <= 8 && colors == 0) {
        colors = 1u << bpp;
    }
    uint64_t pixel_offset = 14u + header_size + (bpp <= 8 ? (uint64_t)colors * 4 : 0);
    if (compression == 3 && header_size == 40) {
        pixel_offset += 12;
    }
    if (pixel_offset > image_size + 14u || image_size > MP_IMAGE_MAX_FILE_BYTES - 14u) {
        set_error(error, error_size, "invalid ICO bitmap layout");
        return ESP_ERR_INVALID_SIZE;
    }
    uint8_t *bmp = mp_malloc(image_size + 14u);
    if (bmp == NULL) {
        return ESP_ERR_NO_MEM;
    }
    bmp[0] = 'B';
    bmp[1] = 'M';
    write_u32(bmp + 2, image_size + 14u);
    memset(bmp + 6, 0, 4);
    write_u32(bmp + 10, (uint32_t)pixel_offset);
    memcpy(bmp + 14, image, image_size);
    write_u32(bmp + 14 + 8, dib_height / 2);
    esp_err_t result = decode_memory(bmp, image_size + 14u, out, error, error_size);
    free(bmp);
    return result;
}

esp_err_t mp_image_decode_icon(const uint8_t *data, size_t length, mp_image_t *out,
                               char *error, size_t error_size)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (data == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (length >= 6 && read_u16(data) == 0 && read_u16(data + 2) == 1) {
        return decode_ico(data, length, out, error, error_size);
    }
    return decode_memory(data, length, out, error, error_size);
}

esp_err_t mp_image_load_icon(const char *path, mp_image_t *out, char *error, size_t error_size)
{
    if (path == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    char *data = NULL;
    size_t length = 0;
    esp_err_t err = mp_store_read_file(path, &data, &length, MP_IMAGE_MAX_FILE_BYTES);
    if (err != ESP_OK) {
        if (error != NULL && error_size != 0) {
            snprintf(error, error_size, "cannot read %s (error %d)", path, (int)err);
        }
        return err;
    }
    err = mp_image_decode_icon((const uint8_t *)data, length, out, error, error_size);
    free(data);
    return err;
}

void mp_image_free(mp_image_t *image)
{
    if (image != NULL) {
        free(image->rgba);
        memset(image, 0, sizeof(*image));
    }
}
