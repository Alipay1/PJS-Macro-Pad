#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define MP_BOOT_RETRIES 5

typedef enum {
    MP_BOOT_LOCAL_CONFIG, MP_BOOT_WIRELESS, MP_BOOT_AUDIO, MP_BOOT_CARD,
    MP_BOOT_CONFIG, MP_BOOT_TOUCH, MP_BOOT_USB, MP_BOOT_KEYBOARD, MP_BOOT_ERROR, MP_BOOT_RELOADING,
} mp_boot_stage_t;

typedef struct {
    uint16_t rotation;
    mp_boot_stage_t stage;
    unsigned retry;
    bool no_card, no_touch;
    unsigned phase; /* indeterminate reload animation; not a retry counter */
} mp_boot_view_t;

/* Publish the first attempt and each retry before performing the operation. */
esp_err_t mp_boot_try(esp_err_t (*attempt)(void), void (*progress)(unsigned retry, void *), void *context);

/* Paint a full native RGB565 panel buffer, before PocketJS owns the display. */
void mp_boot_paint(uint16_t *pixels, const uint8_t *art, const mp_boot_view_t *view);
