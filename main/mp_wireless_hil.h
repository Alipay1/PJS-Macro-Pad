#pragma once

#include <stdbool.h>
#include "esp_err.h"

typedef enum {
    MP_WL_AIC, MP_WL_WIFI_IP, MP_WL_WIFI_START, MP_WL_SCAN,
    MP_WL_BLE_PORT, MP_WL_BLE_HID, MP_WL_BLE_TASK, MP_WL_ADV,
    MP_WL_POINT_COUNT
} mp_wl_point_t;

#ifdef MP_WIRELESS_HIL
typedef struct {
    unsigned enumerations, cis_reads;
    esp_err_t enum_result, cis_result;
} mp_wireless_probe_t;
void mp_wireless_probe_snapshot(mp_wireless_probe_t *out);
bool mp_wireless_hil_fail(mp_wl_point_t point);
void mp_wireless_hil_command(const char *command);
#define MP_WL_CALL(point, call) (mp_wireless_hil_fail(point) ? ESP_FAIL : (call))
#else
/* No UART commands, fault flags, counters or branches in the shipping image. */
#define MP_WL_CALL(point, call) (call)
#endif
