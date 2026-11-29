#pragma once

#include "esp_err.h"
#include <stdint.h>

esp_err_t mp_audio_init(void);
void mp_audio_play_key(void);
#ifdef MP_BOARD_HIL
esp_err_t mp_audio_test_mic(uint32_t ticket);
esp_err_t mp_audio_test_click(uint32_t ticket);
#endif
