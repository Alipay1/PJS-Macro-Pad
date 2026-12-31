#include <stdio.h>
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mp_aic.h"
#include "mp_card.h"
#include "nvs_flash.h"
#include "p4_wireless.h"

static int fails, depth, nvs, erased, netif, loop, created, attached, handlers, destroyed, radio, versions;
static bool reserved, exported;
static esp_netif_t sta;
static bool let_other_worker_finish;
static esp_err_t other_result;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
/* A single sequence forces each retry boundary of the production initializer. */
esp_err_t nvs_flash_init(void) { return ++nvs == 1 ? ESP_ERR_NVS_NO_FREE_PAGES : ESP_OK; }
esp_err_t nvs_flash_erase(void) { ++erased; return ESP_OK; }
esp_err_t esp_netif_init(void) { return ++netif == 1 ? ESP_FAIL : ESP_ERR_INVALID_STATE; }
esp_err_t esp_event_loop_create_default(void) { return ++loop == 1 ? ESP_FAIL : ESP_ERR_INVALID_STATE; }
esp_netif_t *esp_netif_new(const esp_netif_config_t *cfg) { CHECK(cfg); return ++created == 1 ? NULL : &sta; }
esp_err_t esp_netif_attach_wifi_station(esp_netif_t *s) { CHECK(s == &sta); return ++attached == 1 ? ESP_FAIL : ESP_OK; }
esp_err_t esp_wifi_set_default_wifi_sta_handlers(void) { return ++handlers == 1 ? ESP_FAIL : ESP_OK; }
void esp_netif_destroy_default_wifi(esp_netif_t *s) { CHECK(s == &sta); ++destroyed; }
esp_err_t mp_card_set_radio_busy(bool busy) {
    CHECK(depth == 1 && busy != reserved);
    if (busy && exported) return ESP_ERR_INVALID_STATE;
    reserved = busy;
    return ESP_OK;
}
esp_err_t esp_wifi_init(const wifi_init_config_t *cfg) {
    CHECK(cfg && depth == 1 && reserved);
    return ++radio == 1 ? ESP_FAIL : ESP_OK;
}
esp_err_t p4_wireless_get_fw_version(char *buf, size_t len) { ++versions; snprintf(buf,len,"test"); return ESP_OK; }
const char *esp_err_to_name(esp_err_t err) { (void)err; return "test"; }
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *s) { return s; }
int xSemaphoreTake(SemaphoreHandle_t s, unsigned long ticks) {
    CHECK(s && ticks == portMAX_DELAY && depth == 0);
    /* Deterministically schedule the other worker between sampling the attempt
     * number and acquiring the mutex. Its failed load must satisfy both. */
    if (let_other_worker_finish) { let_other_worker_finish=false; other_result=mp_aic_ensure(); }
    ++depth; return 1;
}
int xSemaphoreGive(SemaphoreHandle_t s) { CHECK(s && depth == 1); --depth; return 1; }
int main(void) {
    CHECK(mp_aic_ensure() == ESP_ERR_INVALID_STATE); CHECK(mp_aic_init() == ESP_OK);
    CHECK(mp_aic_ensure() == ESP_FAIL && depth == 0 && loop == 0); /* netif */
    CHECK(mp_aic_ensure() == ESP_FAIL && depth == 0 && created == 0); /* event loop */
    CHECK(mp_aic_ensure() == ESP_ERR_NO_MEM && attached == 0);
    CHECK(mp_aic_ensure() == ESP_FAIL && destroyed == 1 && handlers == 0);
    CHECK(mp_aic_ensure() == ESP_FAIL && destroyed == 2 && radio == 0);
    exported = true;
    CHECK(mp_aic_ensure() == ESP_ERR_INVALID_STATE && !reserved && radio == 0);
    exported = false;
    let_other_worker_finish=true;
    CHECK(mp_aic_ensure() == ESP_FAIL && other_result == ESP_FAIL && destroyed == 2 && radio == 1 && !reserved);
    CHECK(mp_aic_ensure() == ESP_OK); CHECK(mp_aic_ensure() == ESP_OK); CHECK(mp_aic_init() == ESP_OK);
    CHECK(depth == 0 && nvs == 2 && erased == 1 && netif == 2 && loop == 2 && created == 4 &&
          attached == 3 && handlers == 2 && destroyed == 2 && radio == 2 && reserved && versions == 1);
    if (fails) return 1;
    puts("AIC bootstrap: retry, rollback, stage reuse and lock balance passed"); return 0;
}
