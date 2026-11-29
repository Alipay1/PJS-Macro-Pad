#include "mp_panel.h"
#include "esp_board_manager_includes.h"
esp_err_t mp_panel_open(esp_lcd_panel_handle_t *panel)
{
    const char *name = ESP_BOARD_DEVICE_NAME_DISPLAY_LCD;
    dev_display_lcd_config_t *board = NULL;
    esp_err_t err = esp_board_device_get_config(name, (void **)&board);
    if (err != ESP_OK) return err;
    dev_display_lcd_config_t config = *board;
    config.sub_cfg.dsi.dpi_config.num_fbs = 3;
    err = esp_board_device_override_config(name, &config, sizeof(config));
    if (err != ESP_OK) return err;
    err = esp_board_device_init(name);
    if (err != ESP_OK) {
        return err;
    }
    dev_display_lcd_handles_t *lcd = NULL;
    err = esp_board_device_get_handle(ESP_BOARD_DEVICE_NAME_DISPLAY_LCD, (void **)&lcd);
    if (err != ESP_OK || lcd == NULL || lcd->panel_handle == NULL) {
        return err != ESP_OK ? err : ESP_ERR_INVALID_STATE;
    }
    *panel = lcd->panel_handle;
    return ESP_OK;
}
esp_err_t mp_panel_enable_light(void) { return esp_board_device_init(ESP_BOARD_DEVICE_NAME_LCD_BRIGHTNESS); }
