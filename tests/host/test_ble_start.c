#include <assert.h>
#include <stdio.h>
#include "mp_ble_start.h"

static unsigned calls[MP_BLE_RUNNING];
static int fail_at;
static esp_err_t step(mp_ble_phase_t stage) { ++calls[stage]; return (int)stage == fail_at ? ESP_ERR_NO_MEM : ESP_OK; }
static esp_err_t radio(void) { return step(MP_BLE_RADIO); }
static esp_err_t port(void) { return step(MP_BLE_PORT); }
static esp_err_t hid(void) { return step(MP_BLE_HID); }
static esp_err_t identity(void) { return step(MP_BLE_IDENTITY); }
static esp_err_t host(void) { return step(MP_BLE_HOST); }
int main(void) {
    const mp_ble_stage_fn ops[] = {radio, port, hid, identity, host};
    mp_ble_phase_t phase = MP_BLE_RADIO;
    for (fail_at = 0; fail_at < MP_BLE_RUNNING; ++fail_at) {
        assert(mp_ble_resume(&phase,ops) == ESP_ERR_NO_MEM && (int)phase == fail_at);
        for (int i = 0; i < MP_BLE_RUNNING; ++i)
            assert(calls[i] == (i < fail_at ? 2u : i == fail_at ? 1u : 0u));
    }
    assert(mp_ble_resume(&phase,ops) == ESP_OK && phase == MP_BLE_RUNNING);
    for (int retry=0;retry<3;++retry) assert(mp_ble_resume(&phase,ops) == ESP_OK);
    for (int i=0;i<MP_BLE_RUNNING;++i) assert(calls[i]==2);
    puts("BLE startup: all five failure boundaries resume without duplicate initialization");
}
