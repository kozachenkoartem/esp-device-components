#pragma once
#include "esp_err.h"
#include <cstdint>
enum wifi_mode_t { WIFI_MODE_NULL, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA };
enum wifi_ps_type_t { WIFI_PS_NONE, WIFI_PS_MIN_MODEM, WIFI_PS_MAX_MODEM };
inline constexpr int WIFI_STORAGE_RAM = 0;
inline constexpr int WIFI_IF_AP = 0;
inline constexpr int WIFI_IF_STA = 1;
inline constexpr int WIFI_AUTH_WPA2_PSK = 3;
inline constexpr int WIFI_REASON_AUTH_EXPIRE = 2;
inline constexpr int WIFI_REASON_DISASSOC_DUE_TO_INACTIVITY = 4;
inline constexpr int WIFI_REASON_ASSOC_LEAVE = 8;
inline constexpr int WIFI_REASON_BEACON_TIMEOUT = 200;
struct wifi_init_config_t {};
#define WIFI_INIT_CONFIG_DEFAULT() wifi_init_config_t{}
struct wifi_config_t {
    struct { uint8_t ssid[32]{}; uint8_t password[64]{}; uint8_t ssid_len = 0; uint8_t max_connection = 0; int authmode = 0; } ap;
    struct { uint8_t ssid[32]{}; uint8_t password[64]{}; } sta;
};
struct wifi_ap_record_t { uint8_t bssid[6]{}; int8_t rssi = 0; };
struct wifi_event_sta_connected_t { uint8_t ssid[32]{}; uint8_t ssid_len = 0; uint8_t bssid[6]{}; };
struct wifi_event_sta_disconnected_t { uint8_t ssid[32]{}; uint8_t ssid_len = 0; uint8_t bssid[6]{}; uint16_t reason = 4; };
esp_err_t esp_wifi_init(const wifi_init_config_t*);
esp_err_t esp_wifi_set_storage(int);
esp_err_t esp_wifi_set_mode(wifi_mode_t);
esp_err_t esp_wifi_get_mode(wifi_mode_t*);
esp_err_t esp_wifi_set_ps(wifi_ps_type_t);
esp_err_t esp_wifi_get_ps(wifi_ps_type_t*);
esp_err_t esp_wifi_start();
esp_err_t esp_wifi_stop();
esp_err_t esp_wifi_set_config(int, const wifi_config_t*);
esp_err_t esp_wifi_disconnect();
esp_err_t esp_wifi_connect();
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*);
