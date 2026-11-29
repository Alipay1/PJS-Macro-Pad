/* Local UART acceptance image only. Exercise the same requests as Settings;
 * never accept credentials, raw HCI, packets, HID reports or arbitrary input. */
#include "mp_wireless_hil.h"
#include "mp_ble.h"
#include "mp_wifi.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"

static const char *const names[MP_WL_POINT_COUNT] = {
    "AIC", "WIFI_IP", "WIFI_START", "SCAN", "BLE_PORT", "BLE_HID", "BLE_TASK", "ADV"
};
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static int armed = -1;
static unsigned hits, calls[MP_WL_POINT_COUNT];

bool mp_wireless_hil_fail(mp_wl_point_t point)
{
    portENTER_CRITICAL(&lock);
    ++calls[point];
    bool fail = armed == (int)point;
    if (fail) { armed = -1; ++hits; }
    portEXIT_CRITICAL(&lock);
    return fail;
}

void mp_wireless_hil_command(const char *cmd)
{
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (!strcmp(cmd, "STATUS")) {
        mp_ble_status_t b;
        mp_wifi_status_t w;
        mp_wireless_probe_t p;
        mp_wireless_probe_snapshot(&p);
        mp_ble_status(&b);
        mp_wifi_snapshot(&w, NULL, 0);
        unsigned n[MP_WL_POINT_COUNT], h;
        int f;
        portENTER_CRITICAL(&lock);
        memcpy(n, calls, sizeof(n)); h = hits; f = armed;
        portEXIT_CRITICAL(&lock);
        printf("MPWL STATUS ble=%d enabled=%d wifi=%d started=%d scanning=%d aps=%u reason=%d rev=%lu "
               "armed=%s hits=%u aic=%u ip=%u sta=%u scan=%u port=%u hid=%u task=%u adv=%u ble_err=%d i_free=%u i_block=%u enum_calls=%u enum_err=%d cis_calls=%u cis_err=%d\n",
               b.state, b.enabled, w.state, w.started, w.scanning, (unsigned)w.ap_count, w.last_reason,
               (unsigned long)w.revision, f < 0 ? "none" : names[f], h, n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7], b.last_error,
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
               p.enumerations, p.enum_result, p.cis_reads, p.cis_result);
        return;
    }
    if (!strcmp(cmd, "BLE_ON")) err = mp_ble_set_active(true);
    else if (!strcmp(cmd, "BLE_OFF")) err = mp_ble_set_active(false);
    else if (!strcmp(cmd, "WIFI_SCAN")) err = mp_wifi_request_scan();
    else if (!strcmp(cmd, "CLEAR")) {
        portENTER_CRITICAL(&lock); armed = -1; portEXIT_CRITICAL(&lock); err = ESP_OK;
    } else if (!strncmp(cmd, "FAIL ", 5)) {
        for (int i = 0; i < MP_WL_POINT_COUNT; ++i) {
            if (strcmp(cmd + 5, names[i])) continue;
            portENTER_CRITICAL(&lock);
            err = armed < 0 ? ESP_OK : ESP_ERR_INVALID_STATE;
            if (err == ESP_OK) armed = i;
            portEXIT_CRITICAL(&lock);
            break;
        }
    }
    if (err == ESP_ERR_INVALID_ARG) puts("MPWL ERR INVALID_COMMAND");
    else printf("MPWL ACK %s %d\n", cmd, (int)err);
}
