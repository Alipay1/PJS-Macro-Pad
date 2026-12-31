/* HIL-only probes at the public IDF SDIO boundary. They do not change the
 * pins, card commands, frequency, buffers, firmware or the returned result. */
#include "mp_wireless_hil.h"
#include "freertos/FreeRTOS.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "sdmmc_cmd.h"

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static mp_wireless_probe_t probe = { .enum_result = ESP_ERR_INVALID_STATE, .cis_result = ESP_ERR_INVALID_STATE };

void mp_wireless_probe_snapshot(mp_wireless_probe_t *out)
{
    portENTER_CRITICAL(&lock);
    *out = probe;
    portEXIT_CRITICAL(&lock);
}

esp_err_t __real_sdmmc_card_init(const sdmmc_host_t *host, sdmmc_card_t *card);
esp_err_t __wrap_sdmmc_card_init(const sdmmc_host_t *host, sdmmc_card_t *card)
{
    const bool radio = host && !(host->flags & SDMMC_HOST_FLAG_SPI) && host->slot == SDMMC_HOST_SLOT_1;
    int d0 = radio ? gpio_get_level(GPIO_NUM_14) : -1;
    esp_err_t err = __real_sdmmc_card_init(host, card);
    if (radio) {
        portENTER_CRITICAL(&lock);
        ++probe.enumerations;
        probe.enum_result = err;
        probe.cis_result = ESP_ERR_INVALID_STATE;
        portEXIT_CRITICAL(&lock);
        if (err == ESP_OK) {
            ESP_LOGI("mp_sdio", "slot 1 enumeration: %s, functions=%u, clock=%d kHz",
                     esp_err_to_name(err), (unsigned)card->num_io_functions, card->real_freq_khz);
        } else {
            ESP_LOGW("mp_sdio", "slot 1 enumeration failed: %s; DAT0 GPIO14 before=%d after=%d",
                     esp_err_to_name(err), d0, gpio_get_level(GPIO_NUM_14));
        }
    }
    return err;
}

esp_err_t __real_sdmmc_io_get_cis_data(sdmmc_card_t *card, uint8_t *dst, size_t capacity, size_t *size);
esp_err_t __wrap_sdmmc_io_get_cis_data(sdmmc_card_t *card, uint8_t *dst, size_t capacity, size_t *size)
{
    esp_err_t err = __real_sdmmc_io_get_cis_data(card, dst, capacity, size);
    if (card && !(card->host.flags & SDMMC_HOST_FLAG_SPI) && card->host.slot == SDMMC_HOST_SLOT_1) {
        portENTER_CRITICAL(&lock);
        ++probe.cis_reads;
        probe.cis_result = err;
        portEXIT_CRITICAL(&lock);
        ESP_LOGI("mp_sdio", "slot 1 CIS: %s", esp_err_to_name(err));
    }
    return err;
}
