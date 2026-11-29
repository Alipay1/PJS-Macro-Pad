/* Drive the actual Wi-Fi worker one queued Settings request at a time without
 * an RTOS, a router, or a successful module boot. No fake backend in firmware. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "mp_wireless_hil.h"
static size_t copy_string(char *dst, const char *src, size_t size) {
    size_t n = strlen(src); if(size) { size_t take = n < size ? n : size-1; memcpy(dst,src,take); dst[take]=0; } return n;
}
#define strlcpy copy_string
#include "../../main/mp_wifi.c"

const char WIFI_EVENT[]="W", IP_EVENT[]="I";
static int wifi_regs, ip_regs, sta_starts, scans, reads, aic_calls, aic_fail=1;
static int fail_point = -1, injected;
static bool queued, refuse_queue, empty_scan;
static wifi_item_t entry;
static mp_wifi_status_t current(void){mp_wifi_status_t s;mp_wifi_snapshot(&s,NULL,0);return s;}
bool mp_wireless_hil_fail(mp_wl_point_t p) {
    if ((int)p != fail_point) return false;
    fail_point=-1; ++injected; return true;
}
esp_err_t mp_aic_ensure(void){++aic_calls; if(aic_fail){aic_fail=0;return ESP_FAIL;}return ESP_OK;}
const char *esp_err_to_name(esp_err_t err){ (void)err;return "stub"; }
esp_err_t esp_event_handler_instance_register(esp_event_base_t b,int32_t id,esp_event_handler_t cb,void *arg,esp_event_handler_instance_t *out){
    assert(id==ESP_EVENT_ANY_ID && cb==event_handler && !arg && out && !*out);
    if(b==WIFI_EVENT){++wifi_regs;*out=&wifi_regs;}else{assert(b==IP_EVENT);++ip_regs;*out=&ip_regs;} return ESP_OK;
}
esp_err_t esp_wifi_set_mode(int m){assert(m==WIFI_MODE_STA);return ESP_OK;}
esp_err_t esp_wifi_set_storage(int m){assert(m==WIFI_STORAGE_RAM);return ESP_OK;}
esp_err_t esp_wifi_start(void){++sta_starts;return ESP_OK;}
esp_err_t esp_wifi_scan_start(const void *cfg,bool block){assert(!cfg && block);assert(current().scanning);++scans;return ESP_OK;}
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n,wifi_ap_record_t *rs){
    assert(current().scanning && *n>=3);++reads;
    if(empty_scan){*n=0;return ESP_OK;}
    *n=3;rs[0]=(wifi_ap_record_t){.ssid="ap1",.primary=1,.rssi=-55};rs[1]=(wifi_ap_record_t){.ssid="",.rssi=-5};
    rs[2]=(wifi_ap_record_t){.ssid="ap2",.primary=36,.rssi=-20};return ESP_OK;
}
esp_err_t esp_wifi_clear_ap_list(void){return ESP_OK;}
esp_err_t esp_wifi_set_config(int i,wifi_config_t *c){(void)i;(void)c;return ESP_OK;}
esp_err_t esp_wifi_connect(void){return ESP_OK;} esp_err_t esp_wifi_disconnect(void){return ESP_OK;}
int64_t esp_timer_get_time(void){return 100;}
QueueHandle_t xQueueCreate(unsigned n,size_t z){assert(n>0 && z==sizeof(entry));return &entry;}
int xQueueSend(QueueHandle_t q,const void *p,unsigned t){assert(q==&entry && t==0); if(refuse_queue || queued)return 0; memcpy(&entry,p,sizeof(entry));queued=true;return pdTRUE;}
int xQueueReceive(QueueHandle_t q,void *p,unsigned t){assert(q==&entry);(void)t; if(!queued)return 0;memcpy(p,&entry,sizeof(entry));queued=false;return pdTRUE;}
void vQueueDelete(QueueHandle_t q){(void)q;}
int xTaskCreate(void (*fn)(void *),const char *name,unsigned bytes,void *arg,unsigned priority,void *out){assert(fn==wifi_task && name && bytes && !arg && priority && !out);return pdPASS;}
static void run_scan(void){assert(mp_wifi_request_scan()==ESP_OK); assert(mp_wifi_request_scan()==ESP_ERR_INVALID_STATE); wifi_item_t it; assert(xQueueReceive(s_queue,&it,0)); process_item(&it);}
static void expect_error(void){mp_wifi_status_t s=current();assert(s.state==MP_WIFI_ERROR && !s.scanning && s.last_reason!=0);}
int main(void){
    assert(mp_wifi_init()==ESP_OK); run_scan();expect_error();assert(wifi_regs==0);
    fail_point=MP_WL_WIFI_IP;run_scan();expect_error();assert(wifi_regs==1 && ip_regs==0);
    fail_point=MP_WL_WIFI_START;run_scan();expect_error();assert(wifi_regs==1 && ip_regs==1 && !current().started);
    fail_point=MP_WL_SCAN;run_scan();expect_error();assert(current().started && scans==0);
    run_scan();mp_wifi_status_t s;mp_wifi_ap_info_t aps[2];mp_wifi_snapshot(&s,aps,2);
    assert(s.state==MP_WIFI_IDLE && !s.scanning && s.ap_count==2 && !s.last_reason && aps[0].channel==36);
    empty_scan=true;run_scan();assert(!current().ap_count && current().state==MP_WIFI_IDLE);
    refuse_queue=true;assert(mp_wifi_request_scan()==ESP_ERR_TIMEOUT);expect_error();
    assert(injected==3 && aic_calls==4 && wifi_regs==1 && ip_regs==1 && sta_starts==1 && scans==2 && reads==2);
    ip_event_got_ip_t lease = { .ip_info.ip = 7 };event_handler(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,&lease);
    assert(mp_wifi_request_scan()==ESP_ERR_TIMEOUT && current().connected && current().state==MP_WIFI_CONNECTED);
    refuse_queue=false;fail_point=MP_WL_SCAN;run_scan();assert(current().connected && !current().scanning && current().last_reason);
    puts("Wi-Fi startup/scan: queue, partial registration, retries, results and empty scan passed");return 0;
}
