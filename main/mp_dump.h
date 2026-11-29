#pragma once
#include <stdint.h>
#include "esp_err.h"
esp_err_t mp_dump_start(void);
void mp_dump_tick_done(int32_t status);
