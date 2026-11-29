#pragma once
#include "esp_err.h"
#include <stdint.h>
enum { WIFI_AUTH_OPEN, WIFI_AUTH_WEP, WIFI_AUTH_ENTERPRISE = 5 };
enum { WIFI_EVENT_STA_CONNECTED, WIFI_EVENT_STA_DISCONNECTED, IP_EVENT_STA_GOT_IP, IP_EVENT_STA_LOST_IP };
enum { WIFI_IF_STA, WIFI_MODE_STA, WIFI_STORAGE_RAM };
typedef int wifi_auth_mode_t;
typedef struct { uint8_t ssid[33], bssid[6], primary; int8_t rssi; wifi_auth_mode_t authmode; } wifi_ap_record_t;
typedef struct { unsigned ssid_len, channel; uint8_t ssid[32]; } wifi_event_sta_connected_t;
typedef struct { int reason; } wifi_event_sta_disconnected_t;
typedef struct { struct { uint32_t ip; } ip_info; } ip_event_got_ip_t;
typedef struct { struct { uint8_t ssid[32],password[64],bssid[6]; bool bssid_set; struct {wifi_auth_mode_t authmode;} threshold; } sta; } wifi_config_t;
esp_err_t esp_wifi_set_mode(int); esp_err_t esp_wifi_set_storage(int); esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_scan_start(const void *, bool); esp_err_t esp_wifi_scan_get_ap_records(uint16_t *, wifi_ap_record_t *);
esp_err_t esp_wifi_clear_ap_list(void); esp_err_t esp_wifi_set_config(int,wifi_config_t *);
esp_err_t esp_wifi_connect(void); esp_err_t esp_wifi_disconnect(void);
