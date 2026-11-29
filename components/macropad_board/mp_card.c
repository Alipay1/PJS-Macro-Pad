#include "mp_card.h"
#include "mp_bus.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_board_manager_includes.h"
#include "esp_check.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "mp_card";
static SemaphoreHandle_t lock;
static sdspi_device_config_t device;
static sdmmc_card_t *fs_card;
static sdmmc_card_t usb_card;
static sdspi_dev_handle_t usb_device;
static bool exported;
/* A card that failed to mount is not retried for a few seconds: every custom icon asks for its own mount,
 * and each failed attempt costs about 60 ms of SD initialisation. A successful mount or handing the card
 * back from the reader clears it. */
#define MP_CARD_RETRY_MS 3000
static esp_err_t last_mount_err;
static TickType_t failed_at;

static sdmmc_host_t card_host(void)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 5000;
    return host;
}

/* R13-R18 (51k) are all on Q1's switched rail, including the CD pull-up.
 * Isolate the host before opening Q1. Weak pull-downs bleed the isolated
 * rail through those resistors; remove them before powering the card again.
 * Never do this while VFS/MSC owns the medium or the SPI bus is active. */
static esp_err_t cold_start_slot(const dev_fs_fat_sdmmc_pins_t *pins)
{
    const int signals[] = { pins->clk, pins->cmd, pins->d0, pins->d1, pins->d2, pins->d3, pins->cd };
    gpio_config_t io = { .mode = GPIO_MODE_INPUT };
    for (size_t n = 0; n < sizeof(signals) / sizeof(signals[0]); ++n) {
        if (signals[n] < 0) continue;
        if (!GPIO_IS_VALID_GPIO(signals[n])) return ESP_ERR_INVALID_ARG;
        io.pin_bit_mask |= 1ULL << signals[n];
    }
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "isolate TF bus");
    /* The BSP enables its output before writing the default level. Preload
     * OFF after isolating the card signals, then let the BSP own the switch. */
    const gpio_num_t gate = GPIO_NUM_4; /* DevKit v1.1 SD_PWR_EN */
    ESP_RETURN_ON_ERROR(gpio_set_level(gate, 1), TAG, "preload SD_PWR_EN off");
    ESP_RETURN_ON_ERROR(esp_board_device_power_ctrl(ESP_BOARD_DEVICE_NAME_FS_SDCARD, false), TAG, "TF power off");
    ESP_RETURN_ON_ERROR(gpio_input_enable(gate), TAG, "read SD_PWR_EN pad");
    io.pull_down_en = GPIO_PULLDOWN_ENABLE;
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "bleed TF bus");
    vTaskDelay(pdMS_TO_TICKS(120));
    int gate_off = gpio_get_level(gate);
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "release TF bus");
    ESP_RETURN_ON_ERROR(esp_board_device_power_ctrl(ESP_BOARD_DEVICE_NAME_FS_SDCARD, true), TAG, "TF power on");
    vTaskDelay(pdMS_TO_TICKS(60));
    int gate_on = gpio_get_level(gate);
    ESP_LOGI(TAG, "TF gate GPIO%d off=%d on=%d (expected 1/0); idle pads: CMD=%d D0=%d D3=%d CD=%d",
             (int)gate, gate_off, gate_on,
             gpio_get_level(pins->cmd), gpio_get_level(pins->d0), gpio_get_level(pins->d3),
             pins->cd >= 0 ? gpio_get_level(pins->cd) : -1);
    mp_bus_report(MP_SD_POWER, gate_off && !gate_on ? ESP_OK : ESP_ERR_INVALID_RESPONSE, !gate_on, gate_off);
    return ESP_OK;
}

static esp_err_t init_slot(void)
{
    dev_fs_fat_config_t *cfg = NULL;
    ESP_RETURN_ON_ERROR(esp_board_device_get_config(ESP_BOARD_DEVICE_NAME_FS_SDCARD, (void **)&cfg), TAG, "TF slot");
    const dev_fs_fat_sdmmc_pins_t *pins = &cfg->sub_cfg.sdmmc.pins;
    ESP_RETURN_ON_ERROR(cold_start_slot(pins), TAG, "TF cold start");
    spi_bus_config_t bus = {
        .mosi_io_num = pins->cmd, .miso_io_num = pins->d0, .sclk_io_num = pins->clk,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 8192,
    };
    device = (sdspi_device_config_t)SDSPI_DEVICE_CONFIG_DEFAULT();
    device.gpio_cs = pins->d3;
    device.gpio_cd = pins->cd;
    ESP_RETURN_ON_ERROR(spi_bus_initialize(device.host_id, &bus, SDSPI_DEFAULT_DMA), TAG, "TF SPI bus");
    lock = xSemaphoreCreateMutex();
    if (lock == NULL) {
        spi_bus_free(device.host_id);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "TF: ESP-IDF SDSPI at 5 MHz, CS=%d", (int)device.gpio_cs);
    return ESP_OK;
}

static esp_err_t mount_fs(bool force_attempt)
{
    if (!lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (exported || (!force_attempt && last_mount_err != ESP_OK &&
        (TickType_t)(xTaskGetTickCount() - failed_at) < pdMS_TO_TICKS(MP_CARD_RETRY_MS))) {
        esp_err_t err = exported ? ESP_ERR_INVALID_STATE : last_mount_err;
        xSemaphoreGive(lock);
        return err;
    }
    sdmmc_host_t host = card_host();
    const esp_vfs_fat_mount_config_t fat = { .max_files = 2, .format_if_mount_failed = false };
    esp_err_t err = esp_vfs_fat_sdspi_mount("/sdcard", &host, &device, &fat, &fs_card);
    mp_bus_report(MP_SD, err, 0, 0);
    last_mount_err = err;
    if (err != ESP_OK) {
        failed_at = xTaskGetTickCount();
        xSemaphoreGive(lock);
    }
    return err;
}

esp_err_t mp_card_boot_mount(void)
{
    if (!lock) {
        esp_err_t err = init_slot();
        if (err != ESP_OK) return err;
    }
    return mount_fs(true);
}

esp_err_t mp_card_fs_begin(void)
{
    return mount_fs(false);
}

esp_err_t mp_card_fs_end(void)
{
    esp_err_t err = esp_vfs_fat_sdcard_unmount("/sdcard", fs_card);
    fs_card = NULL;
    xSemaphoreGive(lock);
    return err;
}

void mp_card_retry_now(void)
{
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    last_mount_err = ESP_OK;
    xSemaphoreGive(lock);
}

esp_err_t mp_card_usb_begin(sdmmc_card_t **out)
{
    *out = NULL;
    if (!lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    sdmmc_host_t host = card_host();
    esp_err_t err = exported ? ESP_ERR_INVALID_STATE : sdspi_host_init();
    if (err == ESP_OK) err = sdspi_host_init_device(&device, &usb_device);
    if (err == ESP_OK) {
        host.slot = usb_device;
        err = sdmmc_card_init(&host, &usb_card);
        if (err == ESP_OK) {
            exported = true;
            *out = &usb_card;
        } else {
            sdspi_host_remove_device(usb_device);
        }
    }
    xSemaphoreGive(lock);
    return err;
}

void mp_card_usb_end(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (exported) {
        sdspi_host_remove_device(usb_device);
        exported = false;
        last_mount_err = ESP_OK;
    }
    xSemaphoreGive(lock);
}

void mp_card_detect_update(void)
{
    static int last = -1;
    if (!lock || device.gpio_cd < 0) return;
    int present = !gpio_get_level(device.gpio_cd);
    if (present != last && mp_bus_report(MP_CARD_DETECT, ESP_OK, present, 0) == ESP_OK) last = present;
}
