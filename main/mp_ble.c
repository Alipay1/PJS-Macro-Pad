#include "mp_ble.h"
#include "mp_ble_start.h"

#include <string.h>
#include <stdatomic.h>
#include "esp_timer.h"
#include "mp_wireless_hil.h"

#include "esp_event.h"
#include "esp_hidd.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_adv.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "host/ble_uuid.h"
#include "mp_aic.h"
#include "mp_hid.h"
#include "mp_keyboard.h"
#include "nimble/nimble_port.h"
#include "services/gap/ble_svc_gap.h"

#define MP_BLE_QUEUE_DEPTH 16
#define MP_BLE_TAP_DELAY_MS 10

/* Flags (3), keyboard appearance (4), HID UUID (4), and the complete name (2 + N). */
_Static_assert(3 + 4 + 4 + 2 + sizeof(MP_HID_PRODUCT_NAME) - 1 <= BLE_HS_ADV_MAX_SZ,
               "HID product name exceeds the BLE advertising payload");

static const char *TAG = "mp_ble";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static QueueHandle_t s_queue;
static esp_hidd_dev_t *s_dev;
static atomic_bool s_host_ready, s_adv_pending;
/* These stages belong to the BLE worker. Once committed they are never
 * rebuilt on a toggle: the external controller has no hot teardown. */
static mp_ble_phase_t s_phase;
static int64_t s_sync_deadline;
static bool s_hold_active;
static mp_action_t s_hold_action;
static atomic_bool s_neutral_pending = true;
static atomic_uint s_epoch;
static _Atomic uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static struct ble_hs_adv_fields s_adv_fields;
static ble_uuid16_t s_hid_uuid = BLE_UUID16_INIT(0x1812);
static esp_hid_raw_report_map_t s_report_map;
static mp_ble_status_t s_status;

void ble_store_config_init(void);

typedef enum {
    BLE_ITEM_RECONCILE,
    BLE_ITEM_ENABLE,
    BLE_ITEM_DISABLE,
    BLE_ITEM_TAP,
    BLE_ITEM_HOLD_PRESS,
    BLE_ITEM_HOLD_RELEASE,
    BLE_ITEM_CONSUMER,
    BLE_ITEM_RELEASE_ALL,
} ble_item_kind_t;

typedef struct {
    ble_item_kind_t kind;
    unsigned epoch;
    mp_action_t action;
} ble_item_t;

static void set_state(mp_ble_state_t state)
{
    portENTER_CRITICAL(&s_lock);
    s_status.state = state;
    portEXIT_CRITICAL(&s_lock);
}

static bool enabled(void)
{
    portENTER_CRITICAL(&s_lock);
    bool result = s_status.enabled;
    portEXIT_CRITICAL(&s_lock);
    return result;
}

static void start_failed(esp_err_t err)
{
    portENTER_CRITICAL(&s_lock);
    s_status.last_error = err;
    ++s_status.errors;
    s_status.state = s_status.enabled ? MP_BLE_ERROR : MP_BLE_OFF;
    s_status.enabled = false; /* The next tap is a retry, not an OFF toggle. */
    portEXIT_CRITICAL(&s_lock);
    s_sync_deadline = 0;
    ESP_LOGW(TAG, "BLE start failed: %s", esp_err_to_name(err));
}

/* GAP and HID callbacks run on different tasks. Only the BLE worker starts
 * advertising. A full queue already wakes it; the pending bit isn't lost. */
static void request_advertising(void)
{
    s_adv_pending = true;
    const ble_item_t wake = { .kind = BLE_ITEM_RECONCILE };
    xQueueSend(s_queue, &wake, 0);
}

static int gap_event(struct ble_gap_event *event, void *arg);

static esp_err_t advertise(void)
{
    if (!s_host_ready || s_dev == NULL || !enabled() || s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        return ESP_OK;
    }
    if (ble_gap_adv_active()) { set_state(MP_BLE_ADVERTISING); return ESP_OK; }
    int rc = MP_WL_CALL(MP_WL_ADV, ble_gap_adv_set_fields(&s_adv_fields));
    if (rc != 0) {
        ESP_LOGE(TAG, "advertising fields: %d", rc);
        return ESP_FAIL;
    }
    const struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = BLE_GAP_ADV_ITVL_MS(30),
        .itvl_max = BLE_GAP_ADV_ITVL_MS(50),
    };
    rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "advertising start: %d", rc);
        return ESP_FAIL;
    }
    set_state(MP_BLE_ADVERTISING);
    ESP_LOGI(TAG, "advertising as %s", MP_HID_PRODUCT_NAME);
    return ESP_OK;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            int rc = ble_gap_security_initiate(s_conn_handle);
            if (rc != 0 && rc != BLE_HS_EALREADY) {
                ESP_LOGW(TAG, "security initiate: %d", rc);
            }
        } else if (enabled()) {
            request_advertising();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (enabled() && s_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
            request_advertising();
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    default:
        break;
    }
    return 0;
}

static void hid_event(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    (void)arg;
    (void)base;
    (void)event_data;
    switch ((esp_hidd_event_t)id) {
    case ESP_HIDD_START_EVENT:
        s_host_ready = true;
        request_advertising();
        break;
    case ESP_HIDD_CONNECT_EVENT:
        ++s_epoch;
        s_neutral_pending = true;
        set_state(MP_BLE_CONNECTED);
        ESP_LOGI(TAG, "HID host connected");
        break;
    case ESP_HIDD_DISCONNECT_EVENT:
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        ++s_epoch;
        s_neutral_pending = true;
        if (enabled()) {
            set_state(MP_BLE_STARTING);
            request_advertising();
        } else {
            set_state(MP_BLE_OFF);
        }
        ESP_LOGI(TAG, "HID host disconnected");
        break;
    case ESP_HIDD_STOP_EVENT:
        s_host_ready = false;
        set_state(MP_BLE_OFF);
        break;
    default:
        break;
    }
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    vTaskDelete(NULL);
}

static esp_err_t start_port(void)
{
    esp_err_t err = MP_WL_CALL(MP_WL_BLE_PORT, nimble_port_init());
    if (err != ESP_OK) return err;
    memset(&s_adv_fields, 0, sizeof(s_adv_fields));
    s_adv_fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    s_adv_fields.appearance = ESP_HID_APPEARANCE_KEYBOARD;
    s_adv_fields.appearance_is_present = 1;
    s_adv_fields.name = (const uint8_t *)MP_HID_PRODUCT_NAME;
    s_adv_fields.name_len = sizeof(MP_HID_PRODUCT_NAME) - 1;
    s_adv_fields.name_is_complete = 1;
    s_adv_fields.uuids16 = &s_hid_uuid;
    s_adv_fields.num_uuids16 = 1;
    s_adv_fields.uuids16_is_complete = 1;

    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ID | BLE_SM_PAIR_KEY_DIST_ENC;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ID | BLE_SM_PAIR_KEY_DIST_ENC;

    return ESP_OK;
}

static esp_err_t start_hid(void)
{
    esp_hid_device_config_t config = {
        .vendor_id = 0x303A,
        .product_id = 0x8237,
        .version = 0x0100,
        .device_name = MP_HID_PRODUCT_NAME,
        .manufacturer_name = "ESPP4-A",
        .serial_number = "MP4-0001",
        .report_maps = &s_report_map,
        .report_maps_len = 1,
    };
    return MP_WL_CALL(MP_WL_BLE_HID, esp_hidd_dev_init(&config, ESP_HID_TRANSPORT_BLE, hid_event, &s_dev));
}

static esp_err_t configure_identity(void)
{
    if (ble_svc_gap_device_name_set(MP_HID_PRODUCT_NAME) != 0) return ESP_FAIL;
    ble_store_config_init();
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    return ESP_OK;
}

static esp_err_t start_host_task(void)
{
    /* esp_nimble_enable in IDF 6.0.1 ignores xTaskCreate's return value. */
    return MP_WL_CALL(MP_WL_BLE_TASK,
        xTaskCreatePinnedToCore(host_task, "nimble_host", CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE,
                NULL, configMAX_PRIORITIES - 4, NULL, CONFIG_BT_NIMBLE_PINNED_TO_CORE) == pdPASS
                ? ESP_OK : ESP_ERR_NO_MEM);
}

static esp_err_t start_stack(void)
{
    static const mp_ble_stage_fn ops[MP_BLE_RUNNING] = {
        [MP_BLE_RADIO] = mp_aic_ensure, [MP_BLE_PORT] = start_port, [MP_BLE_HID] = start_hid,
        [MP_BLE_IDENTITY] = configure_identity, [MP_BLE_HOST] = start_host_task,
    };
    esp_err_t err = mp_ble_resume(&s_phase, ops);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "startup stage %u: %s", (unsigned)s_phase, esp_err_to_name(err));
        return err;
    }
    return advertise();
}

static esp_err_t send_report(uint8_t id, uint8_t *data, size_t length)
{
    if (s_dev == NULL || !esp_hidd_dev_connected(s_dev)) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = esp_hidd_dev_input_set(s_dev, 0, id, data, length);
    portENTER_CRITICAL(&s_lock);
    if (err == ESP_OK) {
        s_status.reports++;
    } else {
        s_status.errors++;
    }
    portEXIT_CRITICAL(&s_lock);
    return err;
}

typedef struct { unsigned epoch; bool sent; } key_tx_t;

static bool keyboard_edge(void *arg, uint8_t report[MP_KEYBOARD_REPORT_SIZE])
{
    key_tx_t *tx = arg;
    if (tx->sent) vTaskDelay(pdMS_TO_TICKS(MP_KEYBOARD_EDGE_INTERVAL_MS));
    tx->sent = true;
    return tx->epoch == s_epoch && enabled() &&
           send_report(MP_KEYBOARD_REPORT_ID, report, MP_KEYBOARD_REPORT_SIZE) == ESP_OK;
}

static bool send_consumer(const mp_action_t *action)
{
    uint8_t report[MP_CONSUMER_REPORT_SIZE];
    mp_action_consumer_report(action, report);
    return send_report(MP_CONSUMER_REPORT_ID, report, sizeof(report)) == ESP_OK;
}

static bool play_key(const mp_action_t *action, mp_key_gesture_t gesture, unsigned epoch)
{
    if (action->kind == MP_ACTION_CONSUMER && gesture != MP_KEY_CLICK) {
        const mp_action_t *media = gesture == MP_KEY_HOLD_DOWN ? action : NULL;
        if (epoch == s_epoch && enabled() && send_consumer(media)) return true;
    } else {
        key_tx_t tx = { .epoch = epoch };
        if (mp_keyboard_play(action, gesture, keyboard_edge, &tx)) return true;
    }
    s_neutral_pending = true;
    return false;
}

static bool release_reports(void)
{
    uint8_t keyboard[MP_KEYBOARD_REPORT_SIZE] = {0};
    uint8_t consumer[MP_CONSUMER_REPORT_SIZE] = {0};
    bool ok = send_report(MP_KEYBOARD_REPORT_ID, keyboard, sizeof(keyboard)) == ESP_OK;
    ok = (send_report(MP_CONSUMER_REPORT_ID, consumer, sizeof(consumer)) == ESP_OK) && ok;
    s_hold_active = false;
    if (!ok) s_neutral_pending = true;
    return ok;
}

static void process_action(const ble_item_t *item)
{
    if (s_dev == NULL || !esp_hidd_dev_connected(s_dev) || !enabled()) {
        s_hold_active = false;
        return;
    }
    if (atomic_exchange(&s_neutral_pending, false) && !release_reports()) return;
    if (item->epoch != s_epoch) return;
    switch (item->kind) {
    case BLE_ITEM_TAP:
        play_key(&item->action, MP_KEY_CLICK, item->epoch);
        break;
    case BLE_ITEM_HOLD_PRESS:
        s_hold_action = item->action;
        s_hold_active = play_key(&item->action, MP_KEY_HOLD_DOWN, item->epoch);
        /* A quick lift may already be queued behind the last down edge. */
        if (s_hold_active) vTaskDelay(pdMS_TO_TICKS(MP_KEYBOARD_EDGE_INTERVAL_MS));
        break;
    case BLE_ITEM_HOLD_RELEASE:
        if (s_hold_active) {
            s_hold_active = false;
            play_key(&s_hold_action, MP_KEY_HOLD_UP, item->epoch);
        }
        break;
    case BLE_ITEM_CONSUMER:
        send_consumer(&item->action);
        vTaskDelay(pdMS_TO_TICKS(MP_BLE_TAP_DELAY_MS));
        release_reports();
        break;
    case BLE_ITEM_RELEASE_ALL:
        break; /* Wakes the worker; the neutral barrier above does the work. */
    default:
        break;
    }
}

static void ble_task(void *arg)
{
    (void)arg;
    ble_item_t item;
    for (;;) {
        if (atomic_exchange(&s_adv_pending, false) && s_host_ready && enabled()) {
            s_sync_deadline = 0;
            esp_err_t err = advertise();
            if (err != ESP_OK) start_failed(err);
        }
        if (s_sync_deadline && esp_timer_get_time() >= s_sync_deadline) {
            s_sync_deadline = 0;
            if (!s_host_ready && enabled()) start_failed(ESP_ERR_TIMEOUT);
        }
        TickType_t wait = s_sync_deadline ? pdMS_TO_TICKS(250) : portMAX_DELAY;
        if (s_neutral_pending && enabled() && s_dev && esp_hidd_dev_connected(s_dev)) wait = pdMS_TO_TICKS(50);
        if (xQueueReceive(s_queue, &item, wait) != pdTRUE) {
            if (enabled() && s_dev && esp_hidd_dev_connected(s_dev) && atomic_exchange(&s_neutral_pending, false))
                release_reports();
            continue;
        }
        if (item.kind == BLE_ITEM_RECONCILE) continue;
        if (item.kind == BLE_ITEM_ENABLE) {
            if (!enabled() || s_conn_handle != BLE_HS_CONN_HANDLE_NONE) continue;
            set_state(MP_BLE_STARTING);
            esp_err_t err = start_stack();
            if (err != ESP_OK) start_failed(err);
            else if (!s_host_ready) s_sync_deadline = esp_timer_get_time() + 12000000;
        } else if (item.kind == BLE_ITEM_DISABLE) {
            s_sync_deadline = 0;
            s_hold_active = false;
            s_neutral_pending = true;
            if (s_host_ready) {
                int rc = ble_gap_adv_stop();
                if (rc != 0 && rc != BLE_HS_EALREADY) {
                    ESP_LOGD(TAG, "advertising stop: %d", rc);
                }
                if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
                    rc = ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
                    if (rc != 0) {
                        ESP_LOGD(TAG, "disconnect: %d", rc);
                    }
                }
            }
            set_state(MP_BLE_OFF);
        } else {
            process_action(&item);
        }
    }
}

static esp_err_t enqueue(ble_item_kind_t kind, const mp_action_t *action)
{
    if (s_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const ble_item_t item = {
        .kind = kind,
        .epoch = s_epoch,
        .action = action != NULL ? *action : (mp_action_t){0},
    };
    if (kind != BLE_ITEM_HOLD_RELEASE && kind != BLE_ITEM_RELEASE_ALL &&
        kind != BLE_ITEM_DISABLE && uxQueueSpacesAvailable(s_queue) <= 2) {
        return ESP_ERR_TIMEOUT;
    }
    return xQueueSend(s_queue, &item, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t software_self_test(void)
{
    size_t map_length = 0;
    const uint8_t *bytes = mp_hid_report_map(&map_length);
    if (bytes == NULL || map_length == 0) {
        return ESP_FAIL;
    }
    esp_hid_report_map_t *map = esp_hid_parse_report_map(bytes, map_length);
    if (map == NULL) {
        return ESP_FAIL;
    }
    bool keyboard = false, consumer = false;
    for (uint8_t i = 0; i < map->reports_len; ++i) {
        const esp_hid_report_item_t *report = &map->reports[i];
        if (report->protocol_mode != ESP_HID_PROTOCOL_MODE_REPORT ||
            report->report_type != ESP_HID_REPORT_TYPE_INPUT) {
            continue;
        }
        keyboard |= report->report_id == MP_KEYBOARD_REPORT_ID && report->value_len == MP_KEYBOARD_REPORT_SIZE;
        consumer |= report->report_id == MP_CONSUMER_REPORT_ID && report->value_len == MP_CONSUMER_REPORT_SIZE;
    }
    esp_hid_free_report_map(map);
    const mp_action_t key_action = {
        .kind = MP_ACTION_TAP,
        .modifiers = 1,
        .keys = {4},
        .key_count = 1,
    };
    uint8_t key_report[MP_KEYBOARD_REPORT_SIZE];
    mp_action_keyboard_report(&key_action, key_report);
    const uint8_t expected_key[MP_KEYBOARD_REPORT_SIZE] = {1, 0, 4};
    const mp_action_t consumer_action = { .kind = MP_ACTION_CONSUMER, .consumer = 0x00E2 };
    uint8_t consumer_report[MP_CONSUMER_REPORT_SIZE];
    mp_action_consumer_report(&consumer_action, consumer_report);
    if (!keyboard || !consumer || memcmp(key_report, expected_key, sizeof(key_report)) != 0 ||
        consumer_report[0] != 0xE2 || consumer_report[1] != 0) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "software self-test passed: keyboard ID1, consumer ID2");
    return ESP_OK;
}

esp_err_t mp_ble_init(void)
{
    esp_err_t err = software_self_test();
    if (err != ESP_OK) {
        return err;
    }
    size_t map_length = 0;
    s_report_map.data = mp_hid_report_map(&map_length);
    s_report_map.len = (uint16_t)map_length;
    s_queue = xQueueCreate(MP_BLE_QUEUE_DEPTH, sizeof(ble_item_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(ble_task, "mp_ble", 8192, NULL, 5, NULL) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t mp_ble_set_active(bool active)
{
    portENTER_CRITICAL(&s_lock);
    const bool previous = s_status.enabled;
    if (previous == active && s_status.state != MP_BLE_ERROR) {
        portEXIT_CRITICAL(&s_lock);
        return ESP_OK;
    }
    s_status.enabled = active;
    if (active) s_status.last_error = ESP_OK;
    portEXIT_CRITICAL(&s_lock);
    esp_err_t err = enqueue(active ? BLE_ITEM_ENABLE : BLE_ITEM_DISABLE, NULL);
    if (err == ESP_OK && !active) ++s_epoch;
    if (err != ESP_OK) {
        portENTER_CRITICAL(&s_lock);
        s_status.enabled = previous;
        portEXIT_CRITICAL(&s_lock);
    }
    return err;
}

void mp_ble_status(mp_ble_status_t *out)
{
    if (out == NULL) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
}

void mp_ble_tap(const mp_action_t *action)
{
    if (action != NULL && enabled()) {
        enqueue(BLE_ITEM_TAP, action);
    }
}

void mp_ble_hold_press(const mp_action_t *action)
{
    if (action != NULL && enabled()) {
        enqueue(BLE_ITEM_HOLD_PRESS, action);
    }
}

void mp_ble_hold_release(void)
{
    if (enabled() && enqueue(BLE_ITEM_HOLD_RELEASE, NULL) != ESP_OK) {
        mp_ble_release_all();
    }
}

void mp_ble_consumer(const mp_action_t *action)
{
    if (action != NULL && enabled()) {
        enqueue(BLE_ITEM_CONSUMER, action);
    }
}

void mp_ble_release_all(void)
{
    if (enabled()) {
        ++s_epoch;
        s_neutral_pending = true;
        enqueue(BLE_ITEM_RELEASE_ALL, NULL);
    }
}
