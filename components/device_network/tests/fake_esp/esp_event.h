#pragma once
#include "esp_err.h"
#include <cstdint>
using esp_event_base_t = const char*;
using esp_event_handler_t = void (*)(void*, esp_event_base_t, int32_t, void*);
extern esp_event_base_t WIFI_EVENT;
extern esp_event_base_t IP_EVENT;
inline constexpr int ESP_EVENT_ANY_ID = -1;
inline constexpr int WIFI_EVENT_STA_CONNECTED = 1;
inline constexpr int WIFI_EVENT_STA_DISCONNECTED = 2;
inline constexpr int IP_EVENT_STA_GOT_IP = 3;
inline constexpr int IP_EVENT_STA_LOST_IP = 4;
esp_err_t esp_event_loop_create_default();
esp_err_t esp_event_handler_instance_register(esp_event_base_t, int32_t, esp_event_handler_t, void*, void*);
