#pragma once
#include "esp_err.h"
#include <stdint.h>
esp_err_t mp_touch_reset(void);
esp_err_t mp_touch_start(void);
uint32_t mp_touch_errors(void);

#ifdef MP_BOARD_HIL
void mp_touch_stats(uint32_t *samples, uint32_t *io_errors, uint32_t *invalid, uint32_t *presses, uint32_t *lifts);
#endif
