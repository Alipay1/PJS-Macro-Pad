#include "mp_bus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

ESP_EVENT_DEFINE_BASE(MP_BOARD_EVENT);
static esp_event_loop_handle_t loop;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static mp_board_event_t cache[MP_RESOURCE_COUNT];
static bool seen[MP_RESOURCE_COUNT];
static const char *const names[] = {"lcd", "backlight", "touch", "sd", "sd_power", "card_detect",
    "speaker", "mic", "usb", "uart", "wifi", "ble", "camera", "button", "reset"};
_Static_assert(sizeof(names)/sizeof(names[0]) == MP_RESOURCE_COUNT, "resource names");
const char *mp_resource_name(mp_resource_t id) { return (unsigned)id < MP_RESOURCE_COUNT ? names[id] : NULL; }

static void remember(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    portENTER_CRITICAL(&lock);
    cache[id] = *(mp_board_event_t *)data;
    seen[id] = true;
    portEXIT_CRITICAL(&lock);
}
bool mp_bus_latest(mp_resource_t id, mp_board_event_t *out)
{
    if (!mp_resource_name(id) || !out) return false;
    portENTER_CRITICAL(&lock);
    bool valid = seen[id]; *out = cache[id];
    portEXIT_CRITICAL(&lock);
    return valid;
}
esp_err_t mp_bus_start(void)
{
    const esp_event_loop_args_t args = {.queue_size=32, .task_name="board_events",
        .task_priority=5, .task_stack_size=4096, .task_core_id=tskNO_AFFINITY};
    esp_err_t err = esp_event_loop_create(&args, &loop);
    if (err == ESP_OK) err = esp_event_handler_register_with(loop, MP_BOARD_EVENT, ESP_EVENT_ANY_ID, remember, NULL);
    return err;
}
esp_err_t mp_bus_subscribe(mp_resource_t id, esp_event_handler_t handler, void *arg)
{
    if (!loop || !mp_resource_name(id) || !handler) return ESP_ERR_INVALID_ARG;
    return esp_event_handler_register_with(loop, MP_BOARD_EVENT, id, handler, arg);
}
esp_err_t mp_bus_send(mp_resource_t id, mp_board_event_t event)
{
    if (!loop || !mp_resource_name(id)) return ESP_ERR_INVALID_STATE;
    return esp_event_post_to(loop, MP_BOARD_EVENT, id, &event, sizeof(event), pdMS_TO_TICKS(20));
}
esp_err_t mp_bus_report(mp_resource_t id, esp_err_t error, int value, int detail)
{
    return mp_bus_send(id, (mp_board_event_t){.error=error, .value=value, .detail=detail});
}
