#pragma once
#include "esp_err.h"
esp_err_t mp_card_fs_begin(void);
esp_err_t mp_card_fs_end(void);
static inline esp_err_t mp_card_retry_read(void) {
    esp_err_t err = mp_card_fs_end();
    return err == ESP_OK ? mp_card_fs_begin() : err;
}
