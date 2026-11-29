#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "mp_config.h"

typedef enum {
    MP_BLE_OFF,
    MP_BLE_STARTING,
    MP_BLE_ADVERTISING,
    MP_BLE_CONNECTED,
    MP_BLE_ERROR,
} mp_ble_state_t;

typedef struct {
    mp_ble_state_t state;
    bool enabled;
    esp_err_t last_error;
    uint32_t reports;
    uint32_t errors;
} mp_ble_status_t;

esp_err_t mp_ble_init(void);
esp_err_t mp_ble_set_active(bool active);
void mp_ble_status(mp_ble_status_t *out);
void mp_ble_tap(const mp_action_t *action);
void mp_ble_hold_press(const mp_action_t *action);
void mp_ble_hold_release(void);
void mp_ble_consumer(const mp_action_t *action);
void mp_ble_release_all(void);
