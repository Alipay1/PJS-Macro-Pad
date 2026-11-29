#pragma once
#include "esp_err.h"
typedef struct {
    int unused;
} wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() ((wifi_init_config_t){0})
esp_err_t esp_wifi_init(const wifi_init_config_t *config);
