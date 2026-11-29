#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define MP_WIFI_MAX_APS 20

typedef enum {
    MP_WIFI_OFF,
    MP_WIFI_STARTING,
    MP_WIFI_IDLE,
    MP_WIFI_SCANNING,
    MP_WIFI_CONNECTING,
    MP_WIFI_CONNECTED,
    MP_WIFI_ERROR,
} mp_wifi_state_t;

typedef struct {
    char ssid[33];
    uint8_t bssid[6];
    int8_t rssi;
    uint8_t channel;
    uint16_t authmode;
} mp_wifi_ap_info_t;

typedef struct {
    mp_wifi_state_t state;
    uint32_t revision;
    bool started;
    bool scanning;
    bool connected;
    char ssid[33];
    char ip[16];
    uint8_t channel;
    int last_reason;
    size_t ap_count;
} mp_wifi_status_t;

esp_err_t mp_wifi_init(void);
esp_err_t mp_wifi_request_scan(void);
esp_err_t mp_wifi_request_connect(size_t index, const char *password);
esp_err_t mp_wifi_request_disconnect(void);
void mp_wifi_snapshot(mp_wifi_status_t *status, mp_wifi_ap_info_t *aps, size_t capacity);
