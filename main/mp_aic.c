#include "mp_aic.h"
#include "mp_card.h"
#include <stdatomic.h>
#include "mp_wireless_hil.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs_flash.h"
#include "p4_wireless.h"

static const char *TAG = "mp_aic";
static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_storage;
static esp_netif_t *s_sta_netif;
static bool s_nvs_ready, s_netif_ready, s_events_ready, s_ready;
static atomic_uint s_attempt;
static esp_err_t s_last_result;

esp_err_t mp_aic_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_storage);
    }
    return s_lock != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t mp_aic_ensure(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* A second worker waiting on the same slow firmware load consumes its
     * result (including failure). Only a subsequent request starts a retry. */
    const unsigned observed = atomic_load(&s_attempt);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_ready || observed != atomic_load(&s_attempt)) {
        esp_err_t result = s_last_result;
        xSemaphoreGive(s_lock);
        return result;
    }
    const char *stage = "nvs";
    esp_err_t err = ESP_OK;
    if (!s_nvs_ready) {
        err = nvs_flash_init();
        if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            err = nvs_flash_erase();
            if (err == ESP_OK) err = nvs_flash_init();
        }
        s_nvs_ready = err == ESP_OK;
    }
    if (err == ESP_OK && !s_netif_ready) {
        stage = "netif";
        err = esp_netif_init();
        if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;
        s_netif_ready = err == ESP_OK;
    }
    if (err == ESP_OK && !s_events_ready) {
        stage = "event loop";
        err = esp_event_loop_create_default();
        if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;
        s_events_ready = err == ESP_OK;
    }
    if (err == ESP_OK && s_sta_netif == NULL) {
        /* Same order as the BSP example, but the IDF default-STA convenience
         * function asserts on OOM. Leave a failed attempt safe to retry. */
        stage = "STA netif";
        esp_netif_config_t nc = ESP_NETIF_DEFAULT_WIFI_STA();
        esp_netif_t *sta = esp_netif_new(&nc);
        err = sta ? esp_netif_attach_wifi_station(sta) : ESP_ERR_NO_MEM;
        if (err == ESP_OK) err = esp_wifi_set_default_wifi_sta_handlers();
        if (err == ESP_OK) s_sta_netif = sta;
        else if (sta) esp_netif_destroy_default_wifi(sta);
    }
    if (err == ESP_OK) {
        stage = "SDIO / firmware";
        err = mp_card_set_radio_busy(true);
        if (err == ESP_OK) {
            wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
            err = MP_WL_CALL(MP_WL_AIC, esp_wifi_init(&config));
            if (err != ESP_OK) mp_card_set_radio_busy(false);
        }
    }
    if (err == ESP_OK) {
        s_ready = true;
        char version[64];
        if (p4_wireless_get_fw_version(version, sizeof(version)) == ESP_OK) {
            ESP_LOGI(TAG, "AIC8800 firmware %s", version);
        }
        ESP_LOGI(TAG, "wireless driver ready");
    } else {
        ESP_LOGE(TAG, "wireless init failed at %s: %s", stage, esp_err_to_name(err));
    }
    s_last_result = err;
    atomic_fetch_add(&s_attempt, 1);
    xSemaphoreGive(s_lock);
    return err;
}
