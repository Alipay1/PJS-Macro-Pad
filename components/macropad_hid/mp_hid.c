#include "mp_hid.h"

#include <string.h>
#include <stdatomic.h>

#include "class/hid/hid_device.h"
#include "device/usbd.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "esp_log.h"
#include "mp_usb_audio.h"
#include "mp_keyboard.h"

static const char *TAG = "mp_hid";

#define MP_HID_QUEUE_DEPTH 16
#define MP_HID_TRANSFER_TIMEOUT_MS 50

typedef enum {
    MP_HID_ITEM_TAP,
    MP_HID_ITEM_HOLD_PRESS,
    MP_HID_ITEM_HOLD_RELEASE,
    MP_HID_ITEM_CONSUMER,
    MP_HID_ITEM_RELEASE_ALL,
} mp_hid_item_kind_t;

typedef struct {
    mp_hid_item_kind_t kind;
    unsigned epoch;
    mp_action_t action;
} mp_hid_item_t;

/* ---------------------------------------------------------------- */
/* Descriptors                                                      */
/* ---------------------------------------------------------------- */

#define MP_USB_DEVICE_COMMON \
    .bLength = sizeof(tusb_desc_device_t), \
    .bDescriptorType = TUSB_DESC_DEVICE, \
    .bcdUSB = 0x0200, \
    .bDeviceClass = TUSB_CLASS_MISC, \
    .bDeviceSubClass = MISC_SUBCLASS_COMMON, \
    .bDeviceProtocol = MISC_PROTOCOL_IAD, \
    .bMaxPacketSize0 = 64, \
    .idVendor = 0x303A, \
    .bcdDevice = 0x0100, \
    .iManufacturer = 0x01, \
    .iProduct = 0x02, \
    .iSerialNumber = 0x03, \
    .bNumConfigurations = 0x01

static const tusb_desc_device_t device_descriptor = {
    MP_USB_DEVICE_COMMON,
    .idProduct = 0x8237,
};

static const tusb_desc_device_t reader_device_descriptor = {
    MP_USB_DEVICE_COMMON,
    .idProduct = 0x8238,
};

static const tusb_desc_device_qualifier_t device_qualifier = {
    .bLength = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = 64,
    .bNumConfigurations = 0x01,
    .bReserved = 0,
};

#ifdef MP_HIL_KEY_CAPTURE
/* Only the acceptance build wraps the unchanged keyboard/consumer map in a
 * vendor collection. HIDAPI can read the real interrupt IN transfers without
 * typing into the operator's desktop. BLE always gets the unwrapped map. */
#define MP_CAPTURE_PREFIX 0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01
#define MP_USB_SERIAL "MP4-0001-KEYTEST"
#else
#define MP_USB_SERIAL "MP4-0001"
#endif

static const uint8_t hid_report_descriptor[] = {
#ifdef MP_HIL_KEY_CAPTURE
    MP_CAPTURE_PREFIX,
#endif
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(MP_KEYBOARD_REPORT_ID)),
    /* Consumer control: one 16-bit usage, report ID 2. */
    0x05, 0x0C,       /* Usage Page (Consumer) */
    0x09, 0x01,       /* Usage (Consumer Control) */
    0xA1, 0x01,       /* Collection (Application) */
    0x85, MP_CONSUMER_REPORT_ID,
    0x15, 0x00,       /* Logical Minimum (0) */
    0x26, 0xFF, 0x03, /* Logical Maximum (0x3FF) */
    0x19, 0x00,       /* Usage Minimum (0) */
    0x2A, 0xFF, 0x03, /* Usage Maximum (0x3FF) */
    0x75, 0x10,       /* Report Size (16) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x00,       /* Input (Data, Array, Absolute) */
    0xC0,             /* End Collection */
#ifdef MP_HIL_KEY_CAPTURE
    0xc0,             /* End capture-only outer collection */
#endif
};

#define MP_AUDIO_FS_EP_SIZE TUD_AUDIO_EP_SIZE(false, MP_USB_AUDIO_SAMPLE_RATE, 2, 1)
#define MP_AUDIO_HS_EP_SIZE TUD_AUDIO_EP_SIZE(true, MP_USB_AUDIO_SAMPLE_RATE, 2, 1)
#define MP_HID_AUDIO_CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN + TUD_AUDIO20_MIC_ONE_CH_DESC_LEN)
#define MP_READER_CONFIG_LEN (MP_HID_AUDIO_CONFIG_LEN + TUD_MSC_DESC_LEN)

_Static_assert(MP_AUDIO_FS_EP_SIZE <= CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX &&
               MP_AUDIO_HS_EP_SIZE <= CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX, "UAC2 IN packet exceeds transfer buffer");

static const uint8_t configuration_fs_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, 3, 0, MP_HID_AUDIO_CONFIG_LEN, 0, 100),
    TUD_HID_DESCRIPTOR(0, 4, false, sizeof(hid_report_descriptor), 0x81, 16, 1),
    TUD_AUDIO20_MIC_ONE_CH_DESCRIPTOR(1, 5, 2, 16, 0x83, MP_AUDIO_FS_EP_SIZE),
};

static const uint8_t configuration_hs_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, 3, 0, MP_HID_AUDIO_CONFIG_LEN, 0, 100),
    TUD_HID_DESCRIPTOR(0, 4, false, sizeof(hid_report_descriptor), 0x81, 16, 1),
    TUD_AUDIO20_MIC_ONE_CH_DESCRIPTOR(1, 5, 2, 16, 0x83, MP_AUDIO_HS_EP_SIZE),
};

static const uint8_t reader_fs_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, 4, 0, MP_READER_CONFIG_LEN, 0, 100),
    TUD_HID_DESCRIPTOR(0, 4, false, sizeof(hid_report_descriptor), 0x81, 16, 1),
    TUD_MSC_DESCRIPTOR(1, 6, 0x01, 0x82, 64),
    TUD_AUDIO20_MIC_ONE_CH_DESCRIPTOR(2, 5, 2, 16, 0x83, MP_AUDIO_FS_EP_SIZE),
};

static const uint8_t reader_hs_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, 4, 0, MP_READER_CONFIG_LEN, 0, 100),
    TUD_HID_DESCRIPTOR(0, 4, false, sizeof(hid_report_descriptor), 0x81, 16, 1),
    TUD_MSC_DESCRIPTOR(1, 6, 0x01, 0x82, 512),
    TUD_AUDIO20_MIC_ONE_CH_DESCRIPTOR(2, 5, 2, 16, 0x83, MP_AUDIO_HS_EP_SIZE),
};

_Static_assert(sizeof(configuration_fs_descriptor) == MP_HID_AUDIO_CONFIG_LEN, "HID/UAC2 FS descriptor size");
_Static_assert(sizeof(configuration_hs_descriptor) == MP_HID_AUDIO_CONFIG_LEN, "HID/UAC2 HS descriptor size");
_Static_assert(sizeof(reader_fs_descriptor) == MP_READER_CONFIG_LEN, "HID/MSC/UAC2 FS descriptor size");
_Static_assert(sizeof(reader_hs_descriptor) == MP_READER_CONFIG_LEN, "HID/MSC/UAC2 HS descriptor size");

static const char *string_descriptors[] = {
    (const char[]){ 0x09, 0x04 },
    "ESPP4-A",
    MP_HID_PRODUCT_NAME,
    MP_USB_SERIAL,
    MP_HID_PRODUCT_NAME " HID",
    "ES8311 Microphone",
};

static const char *reader_string_descriptors[] = {
    (const char[]){ 0x09, 0x04 },
    "ESPP4-A",
    MP_HID_PRODUCT_NAME " + Card Reader",
    MP_USB_SERIAL,
    MP_HID_PRODUCT_NAME " HID",
    "ES8311 Microphone",
    "TF card",
};

/* ---------------------------------------------------------------- */
/* State                                                            */
/* ---------------------------------------------------------------- */

static QueueHandle_t s_queue;
static TaskHandle_t s_task;
static TaskHandle_t s_sender;
static atomic_bool s_mounted;
static atomic_bool s_suspended;
static bool s_hold_active;
static mp_action_t s_hold_action;
static atomic_bool s_neutral_pending;
static atomic_uint s_epoch; /* Invalidate queued and in-flight gestures at a barrier. */

/* ---------------------------------------------------------------- */
/* TinyUSB callbacks                                                */
/* ---------------------------------------------------------------- */

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return hid_report_descriptor;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                              uint8_t *buffer, uint16_t reqlen)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                           uint8_t const *buffer, uint16_t bufsize)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)bufsize;
}

void tud_hid_report_complete_cb(uint8_t instance, uint8_t const *report, uint16_t len)
{
    (void)instance;
    (void)report;
    (void)len;
    if (s_sender != NULL) {
        xTaskNotifyGive(s_sender);
    }
}

static void usb_event_cb(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
        ESP_LOGI(TAG, "USB attached");
        /* A bus reset can reconfigure without a preceding detach callback.
         * AudioStreaming always starts at alternate setting zero. */
        mp_usb_audio_reset();
        ++s_epoch;
        s_suspended = false;
        s_neutral_pending = true;
        s_mounted = true;
        break;
    case TINYUSB_EVENT_DETACHED:
        ESP_LOGI(TAG, "USB detached");
        mp_usb_audio_reset();
        s_mounted = false;
        ++s_epoch;
        if (s_queue != NULL) {
            xQueueReset(s_queue);
        }
        break;
#ifdef CONFIG_TINYUSB_SUSPEND_CALLBACK
    case TINYUSB_EVENT_SUSPENDED:
        ESP_LOGI(TAG, "USB suspended");
        s_suspended = true;
        ++s_epoch;
        if (s_queue != NULL) {
            xQueueReset(s_queue);
        }
        break;
#endif
#ifdef CONFIG_TINYUSB_RESUME_CALLBACK
    case TINYUSB_EVENT_RESUMED:
        ESP_LOGI(TAG, "USB resumed");
        ++s_epoch;
        s_neutral_pending = true;
        s_suspended = false;
        break;
#endif
    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* Reports                                                          */
/* ---------------------------------------------------------------- */

static bool send_report(uint8_t report_id, const uint8_t *report, size_t len)
{
    if (!s_mounted || s_suspended) {
        return false;
    }
    if (!tud_hid_ready()) {
        /* Wait for the endpoint, bounded by the same transfer timeout. */
        const TickType_t start = xTaskGetTickCount();
        while (!tud_hid_ready()) {
            if (!mp_hid_ready() || xTaskGetTickCount() - start >= pdMS_TO_TICKS(MP_HID_TRANSFER_TIMEOUT_MS)) {
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
    ulTaskNotifyTake(pdTRUE, 0);
    if (!tud_hid_report(report_id, report, len)) {
        return false;
    }
    /* Wait for the transfer to land before the caller sends the release. */
    return ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(MP_HID_TRANSFER_TIMEOUT_MS)) > 0 && mp_hid_ready();
}

typedef struct { unsigned epoch; bool sent; } key_tx_t;

static bool keyboard_edge(void *arg, uint8_t report[MP_KEYBOARD_REPORT_SIZE])
{
    key_tx_t *tx = arg;
    if (tx->sent) vTaskDelay(pdMS_TO_TICKS(MP_KEYBOARD_EDGE_INTERVAL_MS));
    tx->sent = true;
    return tx->epoch == s_epoch && send_report(MP_KEYBOARD_REPORT_ID, report, MP_KEYBOARD_REPORT_SIZE);
}

static bool send_consumer(const mp_action_t *action)
{
    uint8_t report[MP_CONSUMER_REPORT_SIZE];
    mp_action_consumer_report(action, report);
    return send_report(MP_CONSUMER_REPORT_ID, report, sizeof(report));
}

static bool play_key(const mp_action_t *action, mp_key_gesture_t gesture, unsigned epoch)
{
    if (action->kind == MP_ACTION_CONSUMER && gesture != MP_KEY_CLICK) {
        const mp_action_t *media = gesture == MP_KEY_HOLD_DOWN ? action : NULL;
        if (epoch == s_epoch && send_consumer(media)) return true;
    } else {
        key_tx_t tx = { .epoch = epoch };
        if (mp_keyboard_play(action, gesture, keyboard_edge, &tx)) return true;
    }
    s_neutral_pending = true;
    return false;
}

static bool release_everything(void)
{
    s_hold_active = false;
    uint8_t keyboard[MP_KEYBOARD_REPORT_SIZE] = {0}, consumer[MP_CONSUMER_REPORT_SIZE] = {0};
    bool ok = send_report(MP_KEYBOARD_REPORT_ID, keyboard, sizeof(keyboard));
    return send_report(MP_CONSUMER_REPORT_ID, consumer, sizeof(consumer)) && ok;
}

static void hid_task(void *arg)
{
    (void)arg;
    mp_hid_item_t item;
    for (;;) {
        bool received = xQueueReceive(s_queue, &item, pdMS_TO_TICKS(20)) == pdTRUE;
        if (!s_mounted || s_suspended) {
            s_hold_active = false;
            continue;
        }
        if (atomic_exchange(&s_neutral_pending, false) && !release_everything()) {
            s_neutral_pending = true; /* Retry even if the user never presses another key. */
            continue;
        }
        if (!received || item.epoch != s_epoch) continue;
        switch (item.kind) {
        case MP_HID_ITEM_RELEASE_ALL:
            break; /* Wake-up only; the neutral barrier above owns recovery. */
        case MP_HID_ITEM_TAP:
            play_key(&item.action, MP_KEY_CLICK, item.epoch);
            break;
        case MP_HID_ITEM_HOLD_PRESS:
            s_hold_action = item.action;
            s_hold_active = play_key(&item.action, MP_KEY_HOLD_DOWN, item.epoch);
            /* A quick lift may already be queued behind the last down edge. */
            if (s_hold_active) vTaskDelay(pdMS_TO_TICKS(MP_KEYBOARD_EDGE_INTERVAL_MS));
            break;
        case MP_HID_ITEM_HOLD_RELEASE:
            if (s_hold_active) {
                s_hold_active = false;
                play_key(&s_hold_action, MP_KEY_HOLD_UP, item.epoch);
            }
            break;
        case MP_HID_ITEM_CONSUMER:
            send_consumer(&item.action);
            send_consumer(NULL);
            break;
        }
    }
}

/* ---------------------------------------------------------------- */
/* Public API                                                       */
/* ---------------------------------------------------------------- */

static bool enqueue(mp_hid_item_t *item, bool release_path)
{
    if (s_queue == NULL) {
        return false;
    }
    if (!release_path && uxQueueSpacesAvailable(s_queue) <= 2) {
        /* Keep room for releases: drop new actions when the queue is nearly
         * full. */
        return false;
    }
    item->epoch = s_epoch;
    return xQueueSend(s_queue, item, 0) == pdTRUE;
}

esp_err_t mp_hid_start_composite(bool card_reader)
{
    if (s_sender == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    tinyusb_config_t config = TINYUSB_DEFAULT_CONFIG(usb_event_cb, NULL);
    config.descriptor.device = card_reader ? &reader_device_descriptor : &device_descriptor;
    config.descriptor.qualifier = &device_qualifier;
    config.descriptor.string = card_reader ? reader_string_descriptors : string_descriptors;
    config.descriptor.string_count = card_reader
        ? sizeof(reader_string_descriptors) / sizeof(reader_string_descriptors[0])
        : sizeof(string_descriptors) / sizeof(string_descriptors[0]);
    config.descriptor.full_speed_config = card_reader ? reader_fs_descriptor : configuration_fs_descriptor;
    config.descriptor.high_speed_config = card_reader ? reader_hs_descriptor : configuration_hs_descriptor;

    mp_usb_audio_reset();
    esp_err_t err = tinyusb_driver_install(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }
    s_mounted = false;
    s_suspended = false;
    ESP_LOGI(TAG, "USB HID + UAC2 microphone%s started", card_reader ? " + MSC" : "");
    return ESP_OK;
}

esp_err_t mp_hid_start(void)
{
    return mp_hid_start_composite(false);
}

void mp_hid_stop(void)
{
    mp_usb_audio_reset();
    s_mounted = false;
    ++s_epoch;
    s_suspended = false;
    if (s_queue != NULL) {
        xQueueReset(s_queue);
    }
    esp_err_t err = tinyusb_driver_uninstall();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "tinyusb_driver_uninstall: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "HID device stopped");
}

esp_err_t mp_hid_init(void)
{
    if (s_queue == NULL) {
        s_queue = xQueueCreate(MP_HID_QUEUE_DEPTH, sizeof(mp_hid_item_t));
        if (s_queue == NULL) {
            return ESP_ERR_NO_MEM;
        }
        BaseType_t created = xTaskCreatePinnedToCore(hid_task, "mp_hid", 4096, NULL, 5, &s_task, 0);
        if (created != pdPASS) {
            return ESP_ERR_NO_MEM;
        }
        s_sender = s_task;
    }
    return mp_hid_start();
}

bool mp_hid_ready(void)
{
    return s_mounted && !s_suspended;
}

const uint8_t *mp_hid_report_map(size_t *length)
{
    size_t offset = 0, size = sizeof(hid_report_descriptor);
#ifdef MP_HIL_KEY_CAPTURE
    offset = sizeof((const uint8_t[]){ MP_CAPTURE_PREFIX });
    size -= offset + 1;
#endif
    if (length != NULL) {
        *length = size;
    }
    return hid_report_descriptor + offset;
}

void mp_hid_tap(const mp_action_t *action)
{
    if (action == NULL) {
        return;
    }
    mp_hid_item_t item = { .kind = MP_HID_ITEM_TAP, .action = *action };
    enqueue(&item, false);
}

void mp_hid_hold_press(const mp_action_t *action)
{
    if (action == NULL) {
        return;
    }
    mp_hid_item_t item = { .kind = MP_HID_ITEM_HOLD_PRESS, .action = *action };
    enqueue(&item, false);
}

void mp_hid_hold_release(void)
{
    mp_hid_item_t item = { .kind = MP_HID_ITEM_HOLD_RELEASE };
    if (!enqueue(&item, true)) mp_hid_release_all();
}

void mp_hid_consumer(const mp_action_t *action)
{
    if (action == NULL) {
        return;
    }
    mp_hid_item_t item = { .kind = MP_HID_ITEM_CONSUMER, .action = *action };
    enqueue(&item, false);
}

void mp_hid_release_all(void)
{
    if (s_queue == NULL) return; /* Before HID init, there is nothing to release. */
    ++s_epoch;
    s_neutral_pending = true;
    const mp_hid_item_t neutral = { .kind = MP_HID_ITEM_RELEASE_ALL, .epoch = s_epoch };
    /* Only the sender receives tud_hid_report_complete_cb's task notification.
     * Drop unpublished old-page actions and put both neutral reports before
     * any new-page press. An in-flight report completes on that same sender. */
    xQueueReset(s_queue);
    BaseType_t queued = xQueueSendToFront(s_queue, &neutral, 0);
    configASSERT(queued == pdTRUE);
    (void)queued;
}
