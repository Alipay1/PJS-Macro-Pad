/* Publish changes only. Radio drivers keep their own workers/locks and USB
 * remains owned by TinyUSB; never post from an IRQ or a driver spinlock. */
#include "mp_bus.h"
#include "mp_ble.h"
#include "mp_wifi.h"
#include "mp_card.h"
#include "mp_system.h"
#include "mp_usb_audio.h"
#include "mp_hid.h"
#include "mp_runtime_resources.h"
static void changed(mp_resource_t id, esp_err_t err, int value, int detail)
{
    mp_board_event_t old;
    if (!mp_bus_latest(id,&old) || old.error != err || old.value != value || old.detail != detail)
        mp_bus_report(id,err,value,detail);
}
void mp_runtime_resources_tick(void)
{
    mp_card_detect_update();
    mp_wifi_status_t w; mp_wifi_snapshot(&w,NULL,0);
    changed(MP_WIFI, w.state == MP_WIFI_ERROR ? ESP_FAIL : ESP_OK, w.state, w.revision);
    mp_ble_status_t b; mp_ble_status(&b);
    changed(MP_BLE, b.last_error, b.state, b.enabled);
    changed(MP_USB, ESP_OK, mp_system_msc_active(), mp_hid_ready() | (mp_usb_audio_streaming()<<1));
}
