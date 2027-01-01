#include "mp_card.h"
#include "mp_bus.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_board_manager_includes.h"
#include "esp_board_periph.h"
#include "periph_gpio.h"
#include "esp_check.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdlib.h>

static const char *TAG = "mp_card";
static SemaphoreHandle_t lock;
static sdspi_device_config_t device;
static sdmmc_card_t *card;
static sdmmc_card_t raw_card;
static sdmmc_slot_config_t slot;
static bool radio_busy;
static bool exported, spi_live, needs_cycle = true;
static esp_err_t release_error;
static dev_fs_fat_sdmmc_pins_t pins;

/* One ordering for files (read or write) and USB. Width 0 denotes SDSPI.
 * Keep the fastest passing profile until failure, reinsertion or reboot. */
static const struct { int width, khz; } modes[] = {
    {4, SDMMC_FREQ_HIGHSPEED}, {4, SDMMC_FREQ_DEFAULT}, {4, 10000},
    {1, 5000}, {0, SDMMC_FREQ_DEFAULT}, {0, 5000},
};
#define LAST_MODE (sizeof(modes) / sizeof(modes[0]) - 1)
static unsigned mode;

/* A card that failed to mount is not retried for a few seconds: every custom icon asks for its own mount,
 * and each failed attempt may require a fresh power cycle. A successful mount or handing the card
 * back from the reader clears it. */
#define MP_CARD_RETRY_MS 3000
static esp_err_t last_mount_err;
static TickType_t failed_at;

/* R13-R18 (51k) are all on Q1's switched rail, including the CD pull-up.
 * Isolate the host before opening Q1. Weak pull-downs bleed the isolated
 * rail through those resistors; remove them before powering the card again.
 * Never do this while VFS/MSC owns the medium or the SPI bus is active. */
static esp_err_t cold_start_slot(void)
{
    const int signals[] = { pins.clk, pins.cmd, pins.d0, pins.d1, pins.d2, pins.d3, pins.cd };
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
    io.pull_down_en = GPIO_PULLDOWN_ENABLE;
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "bleed TF bus");
    vTaskDelay(pdMS_TO_TICKS(200));
    int gate_off = gpio_get_level(gate);
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "release TF bus");
    ESP_RETURN_ON_ERROR(esp_board_device_power_ctrl(ESP_BOARD_DEVICE_NAME_FS_SDCARD, true), TAG, "TF power on");
    vTaskDelay(pdMS_TO_TICKS(60));
    int gate_on = gpio_get_level(gate);
    ESP_LOGI(TAG, "TF gate GPIO%d off=%d on=%d (expected 1/0); idle pads: CMD=%d D0=%d D3=%d CD=%d",
             (int)gate, gate_off, gate_on,
             gpio_get_level(pins.cmd), gpio_get_level(pins.d0), gpio_get_level(pins.d3),
             pins.cd >= 0 ? gpio_get_level(pins.cd) : -1);
    if (!gate_off || gate_on) ESP_LOGW(TAG, "TF power cycle not confirmed; testing the card anyway");
    mp_bus_report(MP_SD_POWER, gate_off && !gate_on ? ESP_OK : ESP_ERR_INVALID_RESPONSE, !gate_on, gate_off);
    return ESP_OK;
}

static esp_err_t init_slot(void)
{
    dev_fs_fat_config_t *cfg = NULL;
    ESP_RETURN_ON_ERROR(esp_board_device_get_config(ESP_BOARD_DEVICE_NAME_FS_SDCARD, (void **)&cfg), TAG, "TF slot");
    const dev_fs_fat_sdmmc_sub_config_t *sd = &cfg->sub_cfg.sdmmc;
    ESP_RETURN_ON_FALSE(sd->slot == SDMMC_HOST_SLOT_0 && sd->bus_width == 4 && sd->ldo_chan_id == -1 &&
                        !(sd->slot_flags & SDMMC_SLOT_FLAG_UHS1), ESP_ERR_INVALID_ARG, TAG, "expected DevKit TF slot");
    pins = sd->pins;
    slot = (sdmmc_slot_config_t)SDMMC_SLOT_CONFIG_DEFAULT();
    slot.flags = sd->slot_flags;
    slot.clk = pins.clk;
    slot.cmd = pins.cmd;
    slot.cd = pins.cd;
    slot.wp = pins.wp;
    slot.d0 = pins.d0;
    slot.d1 = pins.d1;
    slot.d2 = pins.d2;
    slot.d3 = pins.d3;
    device = (sdspi_device_config_t)SDSPI_DEVICE_CONFIG_DEFAULT();
    device.gpio_cs = pins.d3;
    device.gpio_cd = pins.cd;

    /* Q1 already has R12 to 3V3. Release the gate for OFF instead of driving
     * against a possible short. Keep BSP ownership and enable pad readback. */
    periph_gpio_config_t *gpio = NULL;
    const char *name = ESP_BOARD_PERIPH_NAME_GPIO_SD_POWER;
    ESP_RETURN_ON_ERROR(esp_board_periph_get_config(name, (void **)&gpio), TAG, "TF gate");
    periph_gpio_config_t gate = *gpio;
    gate.gpio_config.mode = GPIO_MODE_INPUT_OUTPUT_OD;
    gate.gpio_config.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_RETURN_ON_ERROR(esp_board_periph_override_config(name, &gate, sizeof(gate)), TAG, "TF gate mode");
    lock = xSemaphoreCreateMutex();
    return lock ? ESP_OK : ESP_ERR_NO_MEM;
}

/* Called under the media lock, after IDF has detached the previous device.
 * Never free the SPI bus or reconfigure pins under a live VFS or USB owner. */
static esp_err_t prepare_bus(void)
{
    if (release_error != ESP_OK) return release_error; /* cannot prove the old lease was released */
    if (!needs_cycle) return ESP_OK;
    if (spi_live) {
        ESP_RETURN_ON_ERROR(spi_bus_free(device.host_id), TAG, "release TF SPI bus");
        spi_live = false;
    }
    ESP_RETURN_ON_ERROR(cold_start_slot(), TAG, "TF cold start");
    if (!modes[mode].width) {
        spi_bus_config_t bus = {
            .mosi_io_num = pins.cmd, .miso_io_num = pins.d0, .sclk_io_num = pins.clk,
            .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 8192,
        };
        ESP_RETURN_ON_ERROR(spi_bus_initialize(device.host_id, &bus, SDSPI_DEFAULT_DMA), TAG, "TF SPI bus");
        spi_live = true;
    }
    needs_cycle = false;
    return ESP_OK;
}

esp_err_t mp_card_set_radio_busy(bool busy)
{
    if (!lock) return ESP_OK;
    xSemaphoreTake(lock, portMAX_DELAY);
    /* A native MSC export cannot be moved while Windows owns the card. */
    esp_err_t err = busy && exported && !spi_live ? ESP_ERR_INVALID_STATE : ESP_OK;
    if (err == ESP_OK) radio_busy = busy;
    xSemaphoreGive(lock);
    return err;
}

static esp_err_t close_card(void)
{
    /* Both IDF defaults use a per-device/slot deinit. VFS owns its card
     * allocation; a raw USB lease only owns the slot. */
    release_error = card == &raw_card ? card->host.deinit_p(card->host.slot)
                                      : esp_vfs_fat_sdcard_unmount("/sdcard", card);
    card = NULL;
    return release_error;
}

static esp_err_t open_card(bool usb)
{
    ESP_RETURN_ON_ERROR(prepare_bus(), TAG, "prepare TF");
    sdmmc_host_t host = spi_live ? (sdmmc_host_t)SDSPI_HOST_DEFAULT() : (sdmmc_host_t)SDMMC_HOST_DEFAULT();
    host.max_freq_khz = modes[mode].khz;
    if (!spi_live) {
        host.slot = SDMMC_HOST_SLOT_0;
        slot.width = modes[mode].width;
    }
    if (!usb) {
        const esp_vfs_fat_mount_config_t fat = { .max_files = 2, .format_if_mount_failed = false };
        return spi_live ? esp_vfs_fat_sdspi_mount("/sdcard", &host, &device, &fat, &card)
                        : esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot, &fat, &card);
    }

    /* Same host, pins and rate, without registering a filesystem under MSC. */
    ESP_RETURN_ON_ERROR(host.init(), TAG, "TF host");
    esp_err_t err = spi_live ? sdspi_host_init_device(&device, &host.slot)
                            : sdmmc_host_init_slot(host.slot, &slot);
    if (err != ESP_OK) {
        if (!spi_live) release_error = sdmmc_host_deinit(); /* no slot was added */
        return err;
    }
    err = sdmmc_card_init(&host, &raw_card);
    if (err != ESP_OK) release_error = host.deinit_p(host.slot);
    else card = &raw_card;
    return err;
}

/* FAT metadata may be readable when longer transfers fail. IDF checks the
 * data CRC. Exercise more than the first block before accepting a profile. */
static esp_err_t probe_read(void)
{
    const size_t sectors = 16;
    void *buf = malloc(sectors * card->csd.sector_size);
    if (!buf) return ESP_ERR_NO_MEM;
    esp_err_t err = ESP_OK;
    for (int i = 0; i < 8 && err == ESP_OK; ++i) err = sdmmc_read_sectors(card, buf, 0, sectors);
    free(buf);
    return err;
}

static void next_mode(void)
{
    if (mode < LAST_MODE) ++mode;
    needs_cycle = true;
}

static void skip_native_modes(void)
{
    while (modes[mode].width) next_mode();
}

/* The boot UI advances one attempt at a time. Later opens run the remaining
 * profiles here, before handing the medium to either owner. */
static esp_err_t acquire_card(bool usb, bool boot)
{
    if (radio_busy) skip_native_modes();
    for (;;) {
        bool probe = needs_cycle || usb;
        esp_err_t err = open_card(usb);
        if (err == ESP_OK && probe) {
            err = probe_read();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "TF multi-block read failed: %s", esp_err_to_name(err));
                ESP_RETURN_ON_ERROR(close_card(), TAG, "release TF probe");
            }
        }
        if (probe || err != ESP_OK) {
            ESP_LOGI(TAG, "TF %s %d-bit %d kHz: %s", modes[mode].width ? "SDMMC" : "SDSPI",
                     err == ESP_OK ? 1 << card->log_bus_width : (modes[mode].width ? modes[mode].width : 1),
                     err == ESP_OK ? card->real_freq_khz : modes[mode].khz, esp_err_to_name(err));
        }
        if (err == ESP_OK || release_error != ESP_OK) return err;
        /* IDF also returns NOT_FOUND for an already claimed controller.
         * A failed AIC load can retain it even after the driver returns. */
        if (err == ESP_ERR_NOT_FOUND && modes[mode].width && pins.cd >= 0 && !gpio_get_level(pins.cd)) {
            skip_native_modes();
        } else {
            bool last = mode == LAST_MODE;
            next_mode();
            if (last || err == ESP_ERR_NOT_FOUND || err == ESP_ERR_NO_MEM) return err;
        }
        if (boot) return err;
    }
}

static esp_err_t finish_mount(esp_err_t err)
{
    mp_bus_report(MP_SD, err, 0, 0);
    last_mount_err = err;
    if (err != ESP_OK) {
        failed_at = xTaskGetTickCount();
        xSemaphoreGive(lock);
    }
    return err;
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
    return finish_mount(acquire_card(false, force_attempt));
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
    esp_err_t err = close_card();
    xSemaphoreGive(lock);
    return err;
}

esp_err_t mp_card_retry_read(void)
{
    /* All files are closed. Keep the lock across the switch so the file
     * cannot be handed to a host in the middle of a retry. */
    esp_err_t err = close_card();
    if (err != ESP_OK) return finish_mount(err);
    next_mode();
    ESP_LOGW(TAG, "TF file I/O error; retrying after reset");
    return finish_mount(acquire_card(false, false));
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
    if (exported) {
        xSemaphoreGive(lock);
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = acquire_card(true, false);
    if (err == ESP_OK) {
        exported = true;
        *out = card;
    }
    xSemaphoreGive(lock);
    return err;
}

void mp_card_usb_end(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (exported) {
        close_card();
        exported = false;
        last_mount_err = ESP_OK;
    }
    xSemaphoreGive(lock);
}

void mp_card_detect_update(void)
{
    static int last = -1;
    if (!lock || device.gpio_cd < 0 || !xSemaphoreTake(lock, 0)) return;
    int present = !gpio_get_level(device.gpio_cd);
    if (!exported && present && last == 0) {
        mode = 0;
        needs_cycle = true;
        last_mount_err = ESP_OK;
    }
    xSemaphoreGive(lock);
    if (present != last && mp_bus_report(MP_CARD_DETECT, ESP_OK, present, 0) == ESP_OK) last = present;
}
