#pragma once
#include "esp_event.h"

/* Fixed-size control plane. No borrowed pointers, PCM or framebuffers. */
typedef enum {
    MP_LCD, MP_BACKLIGHT, MP_TOUCH, MP_SD, MP_SD_POWER, MP_CARD_DETECT,
    MP_SPEAKER, MP_MIC, MP_USB, MP_UART, MP_WIFI, MP_BLE, MP_CAMERA,
    MP_BUTTON, MP_RESET, MP_RESOURCE_COUNT
} mp_resource_t;
typedef struct {
    esp_err_t error;
    int32_t value, detail;
    uint32_t ticket; /* nonzero only for correlated HIL operations */
} mp_board_event_t;
ESP_EVENT_DECLARE_BASE(MP_BOARD_EVENT);
esp_err_t mp_bus_start(void);
/* Boot-lifetime subscriptions. Handlers must not block or perform I/O. */
esp_err_t mp_bus_subscribe(mp_resource_t id, esp_event_handler_t handler, void *arg);
esp_err_t mp_bus_send(mp_resource_t id, mp_board_event_t event);
esp_err_t mp_bus_report(mp_resource_t id, esp_err_t error, int value, int detail);
bool mp_bus_latest(mp_resource_t id, mp_board_event_t *out);
const char *mp_resource_name(mp_resource_t id);
