#include "mp_wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/ip4_addr.h"
#include "mp_aic.h"
#include "mp_wireless_hil.h"

#define MP_WIFI_QUEUE_DEPTH 12
#define MP_WIFI_CONNECT_TIMEOUT_US (20 * 1000 * 1000)

static const char *TAG = "mp_wifi";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static QueueHandle_t s_queue;
static mp_wifi_status_t s_status;
static mp_wifi_ap_info_t s_aps[MP_WIFI_MAX_APS];
/* Application-lifetime registrations. A failure on the IP handler must not
 * register the Wi-Fi handler a second time when the user retries. */
static esp_event_handler_instance_t s_wifi_handler, s_ip_handler;
static bool s_associated;
static volatile bool s_connect_after_disconnect;
static int64_t s_connect_deadline;

typedef enum {
    WIFI_ITEM_SCAN,
    WIFI_ITEM_CONNECT,
    WIFI_ITEM_DISCONNECT,
    WIFI_ITEM_CONNECT_NOW,
} wifi_item_kind_t;

typedef struct {
    wifi_item_kind_t kind;
    char ssid[33];
    char password[64];
    uint8_t bssid[6];
    bool bssid_set;
    uint16_t authmode;
} wifi_item_t;

static void changed_locked(void)
{
    s_status.revision++;
}

static void set_error(int reason)
{
    portENTER_CRITICAL(&s_lock);
    s_status.state = MP_WIFI_ERROR;
    s_status.scanning = false;
    s_status.connected = false;
    s_status.last_reason = reason;
    changed_locked();
    portEXIT_CRITICAL(&s_lock);
}

/* Scanning while associated is allowed; a scanner error is not a disconnect. */
static void scan_error(esp_err_t err)
{
    portENTER_CRITICAL(&s_lock);
    s_status.scanning = false;
    s_status.state = s_status.connected ? MP_WIFI_CONNECTED : MP_WIFI_ERROR;
    s_status.last_reason = err;
    changed_locked();
    portEXIT_CRITICAL(&s_lock);
}

static esp_err_t send_item(const wifi_item_t *item)
{
    if (s_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueSend(s_queue, item, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

static void send_simple_item(wifi_item_kind_t kind)
{
    const wifi_item_t item = { .kind = kind };
    if (send_item(&item) != ESP_OK) {
        set_error(ESP_ERR_TIMEOUT);
    }
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        if (data == NULL) return;
        const wifi_event_sta_connected_t *event = data;
        portENTER_CRITICAL(&s_lock);
        s_associated = true;
        s_status.state = MP_WIFI_CONNECTING;
        s_status.channel = event->channel;
        if (event->ssid_len > 0) {
            size_t length = event->ssid_len <= 32 ? event->ssid_len : 32;
            memcpy(s_status.ssid, event->ssid, length);
            s_status.ssid[length] = '\0';
        }
        changed_locked();
        portEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "associated with %s on %s", s_status.ssid, event->channel <= 14 ? "2.4G" : "5G");
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        const int reason = event != NULL ? event->reason : 0;
        const bool resume = s_connect_after_disconnect;
        portENTER_CRITICAL(&s_lock);
        s_associated = false;
        s_status.connected = false;
        s_status.ip[0] = '\0';
        if (resume) {
            s_status.state = MP_WIFI_CONNECTING;
        } else if (s_status.state == MP_WIFI_CONNECTING) {
            s_status.state = MP_WIFI_ERROR;
            s_status.last_reason = reason;
        } else if (s_status.state != MP_WIFI_ERROR) {
            s_status.state = MP_WIFI_IDLE;
        }
        changed_locked();
        portEXIT_CRITICAL(&s_lock);
        ESP_LOGW(TAG, "station disconnected, reason %d", reason);
        if (s_connect_after_disconnect) {
            s_connect_after_disconnect = false;
            send_simple_item(WIFI_ITEM_CONNECT_NOW);
        }
        return;
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        portENTER_CRITICAL(&s_lock);
        s_status.state = MP_WIFI_CONNECTED;
        s_status.connected = true;
        s_status.last_reason = 0;
        if (event != NULL) {
            snprintf(s_status.ip, sizeof(s_status.ip), IPSTR, IP2STR(&event->ip_info.ip));
        }
        changed_locked();
        portEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "connected, IP %s", s_status.ip);
        return;
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        portENTER_CRITICAL(&s_lock);
        s_status.connected = false;
        s_status.ip[0] = '\0';
        if (s_associated) {
            s_status.state = MP_WIFI_CONNECTING;
        }
        changed_locked();
        portEXIT_CRITICAL(&s_lock);
    }
}

static esp_err_t ensure_started(void)
{
    if (s_status.started) {
        return ESP_OK;
    }
    esp_err_t err = mp_aic_ensure();
    if (err != ESP_OK) {
        return err;
    }
    if (s_wifi_handler == NULL) {
        err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event_handler, NULL, &s_wifi_handler);
        if (err != ESP_OK) return err;
    }
    if (s_ip_handler == NULL) {
        err = MP_WL_CALL(MP_WL_WIFI_IP, esp_event_handler_instance_register(
                IP_EVENT, ESP_EVENT_ANY_ID, event_handler, NULL, &s_ip_handler));
        if (err != ESP_OK) return err;
    }
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) {
        err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    }
    if (err == ESP_OK) {
        err = MP_WL_CALL(MP_WL_WIFI_START, esp_wifi_start());
    }
    if (err != ESP_OK) {
        return err;
    }
    portENTER_CRITICAL(&s_lock);
    s_status.started = true;
    if (s_status.state == MP_WIFI_STARTING) s_status.state = MP_WIFI_SCANNING;
    changed_locked();
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "station started");
    return ESP_OK;
}

static int ap_compare(const void *left, const void *right)
{
    const mp_wifi_ap_info_t *a = left;
    const mp_wifi_ap_info_t *b = right;
    if (a->rssi != b->rssi) {
        return (int)b->rssi - (int)a->rssi;
    }
    return (int)b->channel - (int)a->channel;
}

static void finish_scan(void)
{
    /* Only the Wi-Fi worker uses this scratch array. Do not put 20 driver
     * records on its stack alongside firmware startup and socket callbacks. */
    static wifi_ap_record_t records[MP_WIFI_MAX_APS];
    uint16_t count = MP_WIFI_MAX_APS;
    esp_err_t err = esp_wifi_scan_get_ap_records(&count, records);
    if (err != ESP_OK) {
        esp_wifi_clear_ap_list();
        scan_error(err);
        return;
    }
    mp_wifi_ap_info_t found[MP_WIFI_MAX_APS];
    size_t output = 0;
    for (uint16_t i = 0; i < count; ++i) {
        size_t length = strnlen((const char *)records[i].ssid, 32);
        if (length == 0 || strcmp((const char *)records[i].ssid, "[Hidden ssid]") == 0) {
            continue;
        }
        mp_wifi_ap_info_t *ap = &found[output++];
        memcpy(ap->ssid, records[i].ssid, length);
        ap->ssid[length] = '\0';
        memcpy(ap->bssid, records[i].bssid, sizeof(ap->bssid));
        ap->rssi = records[i].rssi;
        ap->channel = records[i].primary;
        ap->authmode = records[i].authmode;
        ESP_LOGI(TAG, "AP %u: %s, CH %u, %s, RSSI %d", (unsigned)(output - 1), ap->ssid,
                 ap->channel, ap->channel <= 14 ? "2.4G" : "5G", ap->rssi);
    }
    qsort(found, output, sizeof(found[0]), ap_compare);
    portENTER_CRITICAL(&s_lock);
    memcpy(s_aps, found, output * sizeof(found[0]));
    s_status.ap_count = output;
    s_status.scanning = false;
    if (s_status.state == MP_WIFI_SCANNING) s_status.state = MP_WIFI_IDLE;
    s_status.last_reason = 0;
    changed_locked();
    portEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "scan found %u networks", (unsigned)output);
}

static esp_err_t start_connection(const wifi_item_t *item)
{
    wifi_config_t config = {0};
    strlcpy((char *)config.sta.ssid, item->ssid, sizeof(config.sta.ssid));
    strlcpy((char *)config.sta.password, item->password, sizeof(config.sta.password));
    config.sta.threshold.authmode = (wifi_auth_mode_t)item->authmode;
    if (item->bssid_set) {
        config.sta.bssid_set = true;
        memcpy(config.sta.bssid, item->bssid, sizeof(config.sta.bssid));
    }
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err != ESP_OK) {
        return err;
    }
    s_connect_deadline = esp_timer_get_time() + MP_WIFI_CONNECT_TIMEOUT_US;
    if (s_associated || s_status.connected) {
        s_connect_after_disconnect = true;
        err = esp_wifi_disconnect();
        if (err == ESP_OK) {
            return ESP_OK;
        }
        s_connect_after_disconnect = false;
    } else {
        err = esp_wifi_connect();
    }
    return err;
}

static void process_item(const wifi_item_t *item)
{
    esp_err_t err = ESP_OK;
    if (item->kind == WIFI_ITEM_CONNECT_NOW) {
        s_connect_deadline = esp_timer_get_time() + MP_WIFI_CONNECT_TIMEOUT_US;
        err = esp_wifi_connect();
    } else if (item->kind == WIFI_ITEM_DISCONNECT) {
        s_connect_after_disconnect = false;
        s_connect_deadline = 0;
        if (s_status.started && (s_associated || s_status.connected || s_status.state == MP_WIFI_CONNECTING)) {
            err = esp_wifi_disconnect();
        }
        portENTER_CRITICAL(&s_lock);
        s_status.state = MP_WIFI_IDLE;
        s_status.connected = false;
        s_status.ssid[0] = '\0';
        s_status.ip[0] = '\0';
        s_status.channel = 0;
        changed_locked();
        portEXIT_CRITICAL(&s_lock);
    } else {
        err = ensure_started();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "station request %d failed: %s", (int)item->kind, esp_err_to_name(err));
        set_error(err);
        return;
    }
    if (item->kind == WIFI_ITEM_SCAN) {
        /* The BSP exposes a blocking scan. Run it on this worker, not on
         * the UI or event loop. Publish results exactly once, not via a
         * lossy SCAN_DONE queue item (which could leave the UI spinning). */
        err = MP_WL_CALL(MP_WL_SCAN, esp_wifi_scan_start(NULL, true));
        if (err == ESP_OK) finish_scan();
    } else if (item->kind == WIFI_ITEM_CONNECT) {
        err = start_connection(item);
    }
    if (err != ESP_OK) {
        if (item->kind == WIFI_ITEM_SCAN) scan_error(err);
        else set_error(err);
    }
}

static void wifi_task(void *arg)
{
    (void)arg;
    wifi_item_t item;
    for (;;) {
        if (xQueueReceive(s_queue, &item, pdMS_TO_TICKS(1000)) == pdTRUE) {
            process_item(&item);
        }
        if (s_status.state == MP_WIFI_CONNECTING && s_connect_deadline != 0 &&
            esp_timer_get_time() >= s_connect_deadline) {
            ESP_LOGW(TAG, "connection timed out");
            s_connect_after_disconnect = false;
            if (s_status.started) {
                esp_wifi_disconnect();
            }
            s_connect_deadline = 0;
            set_error(ESP_ERR_TIMEOUT);
        }
    }
}

esp_err_t mp_wifi_init(void)
{
    s_queue = xQueueCreate(MP_WIFI_QUEUE_DEPTH, sizeof(wifi_item_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(wifi_task, "mp_wifi", 8192, NULL, 5, NULL) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t mp_wifi_request_scan(void)
{
    portENTER_CRITICAL(&s_lock);
    if (s_status.scanning || s_status.state == MP_WIFI_CONNECTING) {
        portEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_status.scanning = true;
    if (!s_status.connected) {
        s_status.state = s_status.started ? MP_WIFI_SCANNING : MP_WIFI_STARTING;
    }
    s_status.last_reason = 0;
    changed_locked();
    portEXIT_CRITICAL(&s_lock);
    const wifi_item_t item = { .kind = WIFI_ITEM_SCAN };
    esp_err_t err = send_item(&item);
    if (err != ESP_OK) {
        scan_error(err);
    }
    return err;
}

esp_err_t mp_wifi_request_connect(size_t index, const char *password)
{
    if (password == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_item_t item = { .kind = WIFI_ITEM_CONNECT };
    portENTER_CRITICAL(&s_lock);
    if (index >= s_status.ap_count || s_status.state == MP_WIFI_CONNECTING) {
        portEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_ARG;
    }
    const mp_wifi_ap_info_t *ap = &s_aps[index];
    strlcpy(item.ssid, ap->ssid, sizeof(item.ssid));
    memcpy(item.bssid, ap->bssid, sizeof(item.bssid));
    item.bssid_set = true;
    item.authmode = ap->authmode;
    const uint8_t channel = ap->channel;
    portEXIT_CRITICAL(&s_lock);
    const size_t length = strlen(password);
    if (item.authmode >= WIFI_AUTH_ENTERPRISE) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (item.authmode == WIFI_AUTH_WEP) {
        if (length != 5 && length != 13) return ESP_ERR_INVALID_ARG;
    } else if (item.authmode != WIFI_AUTH_OPEN && length < 8) {
        return ESP_ERR_INVALID_ARG;
    }
    if (length >= sizeof(item.password)) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(item.password, password, length + 1);
    portENTER_CRITICAL(&s_lock);
    s_status.state = MP_WIFI_CONNECTING;
    s_status.connected = false;
    s_status.last_reason = 0;
    strlcpy(s_status.ssid, item.ssid, sizeof(s_status.ssid));
    s_status.channel = channel;
    changed_locked();
    portEXIT_CRITICAL(&s_lock);
    esp_err_t err = send_item(&item);
    if (err != ESP_OK) {
        set_error(err);
    }
    return err;
}

esp_err_t mp_wifi_request_disconnect(void)
{
    const wifi_item_t item = { .kind = WIFI_ITEM_DISCONNECT };
    return send_item(&item);
}

void mp_wifi_snapshot(mp_wifi_status_t *status, mp_wifi_ap_info_t *aps, size_t capacity)
{
    if (status == NULL) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    *status = s_status;
    size_t count = capacity < s_status.ap_count ? capacity : s_status.ap_count;
    if (aps != NULL && count > 0) {
        memcpy(aps, s_aps, count * sizeof(*aps));
    }
    portEXIT_CRITICAL(&s_lock);
}
