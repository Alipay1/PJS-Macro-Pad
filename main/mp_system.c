#include "mp_system.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mp_board_io.h"
#include "mp_card.h"
#include "esp_check.h"
#include "esp_log.h"
#include "tinyusb.h"
#include "tinyusb_msc.h"
#include "device/usbd_pvt.h" /* TinyUSB device-task FIFO used by its MSC deferred writes */
#include "freertos/queue.h"
#include "mp_hid.h"
#include "mp_usb_audio.h"
#include "mp_reader_diag.h"

static const char *TAG = "mp_system";

#define MP_BRIGHTNESS_MIN 10
#define MP_BRIGHTNESS_MAX 100

static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;

static struct {
    uint8_t brightness;
    bool msc;
    bool busy;
    bool msc_request_pending;
    bool msc_request_value;
    char message[96];
} s_system = { .brightness = MP_BRIGHTNESS_MAX };

static bool s_msc_usb_installed;
typedef struct { uint32_t ticket; esp_err_t result; } retire_reply_t;
static StaticQueue_t s_retire_queue_struct;
static uint8_t s_retire_queue_data[sizeof(retire_reply_t)];
static QueueHandle_t s_retire_queue;
static uint32_t s_retire_ticket;
static tinyusb_msc_storage_handle_t s_storage;

/* ------------------------------------------------------------------ */
/* Backlight                                                           */
/* ------------------------------------------------------------------ */

static uint8_t clamp_brightness(int value)
{
    if (value < MP_BRIGHTNESS_MIN) {
        return MP_BRIGHTNESS_MIN;
    }
    if (value > MP_BRIGHTNESS_MAX) {
        return MP_BRIGHTNESS_MAX;
    }
    return (uint8_t)value;
}

/* ------------------------------------------------------------------ */
/* Card reader                                                         */
/* ------------------------------------------------------------------ */

static esp_err_t msc_enter(void)
{
    sdmmc_card_t *card;
    ESP_RETURN_ON_ERROR(mp_card_usb_begin(&card), TAG, "open TF for USB");
    mp_reader_diag_probe(card); /* Before MSC or Windows can access the card. */
    mp_hid_stop();
    /* The MSC component exclusively owns this raw card until delete_storage.
     * It handles host eject/remount itself. The application never opens its
     * private FAT mount, and the separate application VFS is not registered. */
    const tinyusb_msc_storage_config_t storage = {
        .medium.card = card,
        .fat_fs = { .base_path = "/reader", .config.max_files = 2, .do_not_format = true },
        .mount_point = TINYUSB_MSC_STORAGE_MOUNT_USB,
    };
    esp_err_t err = tinyusb_msc_new_storage_sdmmc(&storage, &s_storage);
    if (err != ESP_OK) goto restore_hid;
    err = mp_hid_start_composite(true);
    if (err != ESP_OK) {
        tinyusb_msc_delete_storage(s_storage);
        s_storage = NULL;
        goto restore_hid;
    }
    s_msc_usb_installed = true;
    portENTER_CRITICAL(&state_lock);
    s_system.msc = true;
    portEXIT_CRITICAL(&state_lock);
    mp_system_note("读卡器已开启");
    ESP_LOGI(TAG, "card reader mode on: %s %u-bit %d kHz, MSC %d B",
             (card->host.flags & SDMMC_HOST_FLAG_SPI) ? "SDSPI" : "SDMMC",
             1u << card->log_bus_width, card->real_freq_khz, CONFIG_TINYUSB_MSC_BUFSIZE);
    return ESP_OK;

restore_hid:
    mp_card_usb_end();
    if (mp_hid_start() != ESP_OK) ESP_LOGE(TAG, "could not restore HID");
    return err;
}

/* TinyUSB executes block I/O (including deferred WRITE10) on its USB task.
 * Disconnect now, then retire the LUN on that task, not by killing it in
 * the middle of a transfer. There is no SCSI-eject / host-owner gate. */
static void retire_lun(void *context)
{
    retire_reply_t reply = { .ticket = (uint32_t)(uintptr_t)context, .result = ESP_OK };
    /* The USB task is the sole owner of s_storage during retirement. A late
     * or retried callback is harmless and never touches the caller's stack. */
    if (s_storage) {
        reply.result = tinyusb_msc_set_storage_mount_point(s_storage, TINYUSB_MSC_STORAGE_MOUNT_USB);
        if (reply.result == ESP_OK) reply.result = tinyusb_msc_delete_storage(s_storage);
        if (reply.result == ESP_OK) s_storage = NULL;
    }
    xQueueOverwrite(s_retire_queue, &reply);
}

static esp_err_t msc_exit(void)
{
    if (s_msc_usb_installed) {
        if (!s_retire_queue) s_retire_queue = xQueueCreateStatic(1, sizeof(retire_reply_t),
                s_retire_queue_data, &s_retire_queue_struct);
        tud_disconnect();
        esp_err_t err = ESP_ERR_TIMEOUT;
        for (unsigned attempt = 0; attempt < 4; ++attempt) {
            const uint32_t ticket = ++s_retire_ticket;
            usbd_defer_func(retire_lun, (void *)(uintptr_t)ticket, false);
            retire_reply_t reply;
            TickType_t remaining = pdMS_TO_TICKS(750);
            TimeOut_t timeout;
            vTaskSetTimeOutState(&timeout);
            err = ESP_ERR_TIMEOUT;
            while (xQueueReceive(s_retire_queue, &reply, remaining) == pdTRUE) {
                if (reply.ticket == ticket) { err = reply.result; break; }
                if (xTaskCheckForTimeOut(&timeout, &remaining)) break;
            }
            if (err != ESP_ERR_TIMEOUT && err != ESP_ERR_INVALID_STATE) break;
        }
        ESP_RETURN_ON_ERROR(err, TAG, "release MSC storage");
        mp_usb_audio_reset();
        ESP_RETURN_ON_ERROR(tinyusb_driver_uninstall(), TAG, "stop MSC USB");
        s_msc_usb_installed = false;
    }
    mp_card_usb_end();
    portENTER_CRITICAL(&state_lock);
    s_system.msc = false;
    portEXIT_CRITICAL(&state_lock);
    ESP_RETURN_ON_ERROR(mp_hid_start(), TAG, "restore HID");
    mp_system_note("读卡器已关闭");
    ESP_LOGI(TAG, "card reader mode off");
    return ESP_OK;
}

void mp_system_request_msc(bool on)
{
    portENTER_CRITICAL(&state_lock);
    if (!s_system.busy && on != s_system.msc) {
        s_system.msc_request_value = on;
        s_system.msc_request_pending = true;
        s_system.busy = true;
    }
    portEXIT_CRITICAL(&state_lock);
}

bool mp_system_process(bool (*before_exit)(void))
{
    portENTER_CRITICAL(&state_lock);
    bool pending = s_system.msc_request_pending;
    bool want = s_system.msc_request_value;
    s_system.msc_request_pending = false;
    portEXIT_CRITICAL(&state_lock);
    if (!pending) return false;
    bool prepared = !want && before_exit();
    if (want) mp_reader_diag_begin();
    esp_err_t err = want ? msc_enter() : prepared ? msc_exit() : ESP_ERR_INVALID_STATE;
    if (!mp_system_msc_active()) mp_reader_diag_end();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "card reader: %s", esp_err_to_name(err));
        mp_system_note("读卡器切换失败");
    }
    portENTER_CRITICAL(&state_lock);
    s_system.busy = false;
    portEXIT_CRITICAL(&state_lock);
    return prepared;
}

bool mp_system_msc_active(void)
{
    portENTER_CRITICAL(&state_lock);
    bool active = s_system.msc;
    portEXIT_CRITICAL(&state_lock);
    return active;
}

void mp_system_status(mp_system_status_t *out)
{
    if (out == NULL) return;
    portENTER_CRITICAL(&state_lock);
    out->brightness = s_system.brightness;
    out->msc = s_system.msc;
    out->busy = s_system.busy;
    memcpy(out->message, s_system.message, sizeof(out->message));
    portEXIT_CRITICAL(&state_lock);
}

uint8_t mp_system_brightness(void)
{
    portENTER_CRITICAL(&state_lock);
    uint8_t value = s_system.brightness;
    portEXIT_CRITICAL(&state_lock);
    return value;
}

void mp_system_set_brightness(uint8_t percent)
{
    uint8_t value = clamp_brightness(percent);
    portENTER_CRITICAL(&state_lock);
    s_system.brightness = value;
    portEXIT_CRITICAL(&state_lock);
    mp_backlight_apply(value);
}

void mp_system_note(const char *message)
{
    portENTER_CRITICAL(&state_lock);
    strlcpy(s_system.message, message, sizeof(s_system.message));
    portEXIT_CRITICAL(&state_lock);
}

void mp_system_init(void)
{
    mp_backlight_init(s_system.brightness);
    s_system.message[0] = '\0';
}
