/* PJS Macro Pad: ESPP4-A board, TF configuration, USB HID and the PocketJS
 * guest that paints the pages. */
#include <inttypes.h>
#include <string.h>

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "mp_aic.h"
#include "mp_audio.h"
#include "mp_ble.h"
#include "mp_bridge.h"
#include "mp_boot.h"
#include "mp_card.h"
#include "mp_config.h"
#include "mp_config_store.h"
#include "mp_display.h"
#include "mp_hid.h"
#include "mp_input.h"
#include "mp_bus.h"
#include "mp_touch.h"
#include "mp_board_io.h"
#include "services/mp_runtime_resources.h"
#include "esp_system.h"
#include "mp_layout.h"
#include "mp_dump.h"
#include "mp_wheel_trace.h"
#include "mp_wifi.h"
#include "esp_timer.h"
#include "mp_system.h"
#include "mp_ui.h"

static const char *TAG = "macropad";

/* Firmware pages remain available even without a readable TF card. */
static mp_config *s_builtin;
static char s_active_key[MP_PROFILE_KEY_MAX + 1]; /* empty for firmware-only layout */
extern const char default_config[] asm("_binary_default_macropad_yaml_start");

static bool prepare_reader_exit(void)
{
    if (!mp_ui_stop()) return false;
    ESP_ERROR_CHECK_WITHOUT_ABORT(mp_display_loading_begin(mp_ui_rotation()));
    return true;
}

static void restart_ui(const mp_config *deck, const char *failure_message)
{
    uint16_t rotation = mp_ui_rotation();
    esp_err_t err = mp_ui_start(rotation, deck);
    if (err != ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(mp_display_show_reload_error(rotation));
        mp_system_note(failure_message);
        ESP_LOGE(TAG, "guest restart failed: %s", esp_err_to_name(err));
    }
}

static void reload_config(const char *key, mp_config **current, uint32_t *generation,
                          const char *success_message, const char *failure_message)
{
    mp_config_load_result_t loaded = { 0 };
    mp_config_diag_t diag;
    esp_err_t err = mp_config_reload(key, s_builtin, &loaded, &diag);
    if (err == ESP_OK) {
        mp_config *previous = *current;
        *current = loaded.config;
        strcpy(s_active_key, loaded.key);
        mp_bridge_active_profile(s_active_key);
        *generation = *generation + 1;
        mp_config_set_generation(loaded.config, *generation);
        mp_bridge_set_config(*current, *generation, "");
        if (previous != s_builtin) {
            mp_config_free(previous);
        }
        ESP_LOGI(TAG, "reload: %u pages, %u keys, brightness %u", mp_config_page_count(*current),
                 mp_config_button_count(*current), mp_config_brightness(*current));
        ESP_LOGI(TAG, "active YAML: %s", s_active_key);
        mp_system_set_brightness(mp_config_brightness(*current));
        mp_system_note(success_message);
        uint16_t rotation = mp_config_rotation(*current);
        if (rotation != mp_ui_rotation()) {
            ESP_LOGW(TAG, "display.rotation changed to %u; restart the device to apply it",
                     (unsigned)rotation);
        }
        restart_ui(*current, failure_message);
        return;
    }
    char message[320];
    snprintf(message, sizeof(message), "%.79s:%d %.159s", diag.path, diag.line, diag.message);
    ESP_LOGW(TAG, "reload rejected: %s", message);
    mp_bridge_set_error(message);
    /* A rejected card edit must not replace the live, known-good layout. */
    mp_system_note(failure_message);
    restart_ui(*current, failure_message);
}

static void boot_stage(mp_boot_view_t *view, mp_boot_stage_t stage)
{
    view->stage = stage;
    view->retry = 0;
    ESP_ERROR_CHECK_WITHOUT_ABORT(mp_display_show_boot(view));
}

static void boot_attempt(unsigned retry, void *context)
{
    mp_boot_view_t *view = context;
    view->retry = retry;
    ESP_ERROR_CHECK_WITHOUT_ABORT(mp_display_show_boot(view));
    if (retry) {
        ESP_LOGI(TAG, "%s retry %u/%u", view->stage == MP_BOOT_CARD ? "SD mount" : "touch",
                 retry, (unsigned)MP_BOOT_RETRIES);
        vTaskDelay(pdMS_TO_TICKS(450));
    }
}

void app_main(void)
{
    int64_t app_start = esp_timer_get_time();
    mp_boot_view_t boot = {.rotation = MP_ROTATION_90, .stage = MP_BOOT_LOCAL_CONFIG};
    ESP_ERROR_CHECK(mp_bus_start());
    ESP_ERROR_CHECK(mp_input_subscribe());
    mp_bus_report(MP_RESET, ESP_OK, esp_reset_reason(), 0);
    if (mp_touch_reset() != ESP_OK) ESP_LOGW(TAG, "touch reset unavailable");
    esp_err_t display_err = mp_display_start_boot(&boot);
    mp_bus_report(MP_LCD, display_err, MP_PANEL_WIDTH, MP_PANEL_HEIGHT);
    ESP_ERROR_CHECK(display_err);
    ESP_LOGI(TAG, "boot splash submitted, backlight on, app +%" PRId64 " ms",
             (esp_timer_get_time() - app_start) / 1000);
    mp_system_init();
    esp_err_t button_err = mp_button_start();
    if (button_err != ESP_OK) mp_bus_report(MP_BUTTON, button_err, 0, 0);
    mp_config_diag_t diag = {0};
    ESP_ERROR_CHECK(mp_config_parse(default_config, strlen(default_config), &s_builtin, &diag));
    /* Use the last saved orientation while the card is still being mounted. */
    mp_config_load_result_t loaded = {0};
    mp_config_load_backup(s_builtin, &loaded, &diag);
    mp_config *config = loaded.config ? loaded.config : s_builtin;
    boot.rotation = mp_config_rotation(config);
    mp_system_set_brightness(mp_config_brightness(config));
    boot_stage(&boot, MP_BOOT_WIRELESS);
    ESP_ERROR_CHECK(mp_aic_init());
    ESP_ERROR_CHECK(mp_ble_init());
    ESP_ERROR_CHECK(mp_wifi_init());
    boot_stage(&boot, MP_BOOT_AUDIO);
    esp_err_t audio_err = mp_audio_init();
    mp_bus_report(MP_SPEAKER, audio_err, 0, 0);
    if (audio_err != ESP_OK) mp_bus_report(MP_MIC, audio_err, 0, 0);
    if (audio_err != ESP_OK) ESP_LOGW(TAG, "speaker unavailable");

    boot.stage = MP_BOOT_CARD;
    esp_err_t err = mp_boot_try(mp_card_boot_mount, boot_attempt, &boot);
    boot.no_card = err != ESP_OK;
    boot_stage(&boot, MP_BOOT_CONFIG);
    if (!boot.no_card) {
        mp_config_load_result_t card;
        err = mp_config_load_mounted(loaded.key[0] ? loaded.key : MP_PROFILE_LEGACY, s_builtin, &card, &diag);
        if (err == ESP_OK) {
            mp_config_free(loaded.config);
            loaded = card;
        }
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "card config unavailable: %s; %s", esp_err_to_name(err),
                                 boot.no_card ? "mount failed" : diag.message);
    uint32_t generation = 0;
    if (loaded.config) {
        config = loaded.config;
        generation = loaded.generation + 1;
        mp_config_set_generation(config, generation);
        ESP_LOGI(TAG, "config: %u pages, %u buttons, rotation %u, from %s",
                 (unsigned)mp_config_page_count(config), (unsigned)mp_config_button_count(config),
                 (unsigned)mp_config_rotation(config), loaded.source == MP_CONFIG_SOURCE_SDCARD ? "sdcard" : "flash");
    } else {
        ESP_LOGW(TAG, "using firmware pages");
    }
    uint16_t rotation = mp_config_rotation(config);
    boot.rotation = rotation;
    mp_system_set_brightness(mp_config_brightness(config));
    boot.stage = MP_BOOT_TOUCH;
    esp_err_t touch_err = mp_boot_try(mp_touch_start, boot_attempt, &boot);
    boot.no_touch = touch_err != ESP_OK;
    if (boot.no_touch) mp_bus_report(MP_TOUCH, touch_err, -1, -1);
    boot_stage(&boot, MP_BOOT_USB);
    TickType_t notice_at = xTaskGetTickCount();
    strcpy(s_active_key, loaded.key);
    ESP_LOGI(TAG, "active YAML: %s", s_active_key[0] ? s_active_key : "(builtin)");
    mp_bridge_begin(config, generation);
    mp_bridge_active_profile(s_active_key);
    mp_bridge_set_config(config, generation, "");
    if (mp_hid_init() != ESP_OK) {
        ESP_LOGE(TAG, "HID init failed");
    }
    mp_wheel_trace_init();
    esp_err_t uart_err = mp_dump_start();
    mp_bus_report(MP_UART, uart_err, CONFIG_ESP_CONSOLE_UART_BAUDRATE, 0);
    if (uart_err != ESP_OK) ESP_LOGW(TAG, "debug capture unavailable");
    if (boot.no_touch || boot.no_card) vTaskDelayUntil(&notice_at, pdMS_TO_TICKS(850));
    boot_stage(&boot, MP_BOOT_KEYBOARD);
    if (mp_ui_start(rotation, config) != ESP_OK) {
        boot_stage(&boot, MP_BOOT_ERROR);
        ESP_LOGE(TAG, "PocketJS guest did not start");
    }

    uint32_t tick = 0;
    while (true) {
        mp_runtime_resources_tick();
        bool ui_stopped = mp_system_process(prepare_reader_exit);
        bool now_msc = mp_system_msc_active();
        if (ui_stopped && !now_msc) {
            /* The card is back with the application: pick up edits made from
             * the host while the reader was active. */
            reload_config(s_active_key[0] ? s_active_key : MP_PROFILE_LEGACY, &config, &generation, "配置已读取", "配置未更新");
        } else if (ui_stopped) {
            /* USB could not relinquish the card. Restore the settings UI
             * without attempting a filesystem read from the exported medium. */
            restart_ui(config, "读卡器切换失败");
        }
        mp_bridge_set_usb(mp_hid_ready());
        char key[MP_PROFILE_KEY_MAX + 1];
        mp_bridge_request_t request = mp_bridge_take_request(key);
        if (request != MP_BRIDGE_REQUEST_NONE) {
            mp_card_retry_now(); /* an explicit save or load is never refused by the mount back-off */
            if (request == MP_BRIDGE_REQUEST_LIST) {
                mp_profile_list_t list = {0};
                esp_err_t err = now_msc ? ESP_ERR_INVALID_STATE : mp_profile_list(&list);
                ESP_LOGI(TAG, "YAML file list: %u (%s)", (unsigned)list.count, esp_err_to_name(err));
                mp_bridge_publish_profiles(&list, err);
            } else if (now_msc) {
                mp_bridge_set_error("读卡器模式占用 TF 卡，退出后再操作配置");
                mp_system_note("请先退出读卡器");
            } else if (request == MP_BRIDGE_REQUEST_SAVE) {
                esp_err_t err = config != NULL
                    ? mp_config_save_sdcard(key, config, mp_system_brightness()) : ESP_ERR_INVALID_STATE;
                mp_system_note(err == ESP_OK ? "配置已保存" : "配置保存失败");
                if (err == ESP_OK) {
                    strcpy(s_active_key, key); mp_bridge_active_profile(key);
                    ESP_LOGI(TAG, "saved YAML: %s", key);
                } else {
                    ESP_LOGW(TAG, "configuration save failed: %s", esp_err_to_name(err));
                    mp_bridge_set_error("配置保存失败");
                }
            } else {
                if (prepare_reader_exit()) reload_config(key, &config, &generation, "配置已读取", "配置读取失败");
                else mp_system_note("配置读取失败");
            }
        }
        if (++tick % 60 == 0) {
            mp_bridge_stats_t stats;
            mp_bridge_stats(&stats);
            mp_ui_log_stats();
            ESP_LOGI(TAG, "page %u, touches %" PRIu32 "/%" PRIu32 ", actions %" PRIu32
                          ", touch bus errors %" PRIu32 ", heap %u KiB",
                     (unsigned)mp_bridge_page(), stats.touch_down, stats.touch_rejected,
                     stats.actions, mp_touch_errors(),
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}
