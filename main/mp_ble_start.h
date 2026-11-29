#pragma once
#include "esp_err.h"

/* The worker owns this cursor; the controller, HID service and NimBLE task
 * stay resident across OFF. Advance only after a stage succeeds. Advertising
 * is separate because it must wait for the HID host-sync event on each start. */
typedef enum { MP_BLE_RADIO, MP_BLE_PORT, MP_BLE_HID, MP_BLE_IDENTITY, MP_BLE_HOST, MP_BLE_RUNNING } mp_ble_phase_t;
typedef esp_err_t (*mp_ble_stage_fn)(void);

static inline esp_err_t mp_ble_resume(mp_ble_phase_t *phase, const mp_ble_stage_fn ops[MP_BLE_RUNNING])
{
    while (*phase < MP_BLE_RUNNING) {
        esp_err_t err = ops[*phase]();
        if (err != ESP_OK) return err;
        ++*phase;
    }
    return ESP_OK;
}
