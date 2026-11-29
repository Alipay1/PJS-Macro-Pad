#include "mp_board_io.h"
#include "mp_bus.h"
#include "esp_board_manager_includes.h"
#include "iot_button.h"
static void edge(void *button, void *level)
{
    mp_bus_report(MP_BUTTON, ESP_OK, (intptr_t)level, 0);
}
esp_err_t mp_button_start(void)
{
    const char *name = "boot_button";
    dev_button_handles_t *dev = NULL;
    esp_err_t err = esp_board_device_init(name);
    if (err != ESP_OK) return err;
    err = esp_board_device_get_handle(name, (void **)&dev);
    if (err == ESP_OK && (!dev || !dev->num_buttons || !dev->button_handles[0])) err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) err = iot_button_register_cb(dev->button_handles[0], BUTTON_PRESS_DOWN, NULL, edge, (void *)1);
    if (err == ESP_OK) err = iot_button_register_cb(dev->button_handles[0], BUTTON_PRESS_UP, NULL, edge, NULL);
    if (err != ESP_OK) esp_board_device_deinit(name);
    else mp_bus_report(MP_BUTTON, ESP_OK, iot_button_get_key_level(dev->button_handles[0]), 0);
    return err;
}
