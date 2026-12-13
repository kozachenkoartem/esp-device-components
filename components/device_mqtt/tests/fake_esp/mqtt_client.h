#pragma once

#include "esp_err.h"

#include <cstddef>
#include <cstdint>

using esp_event_base_t = const char*;
using esp_mqtt_client_handle_t = void*;
using esp_mqtt_event_id_t = int32_t;
using esp_event_handler_t = void (*)(void*, esp_event_base_t, int32_t, void*);

constexpr esp_mqtt_event_id_t MQTT_EVENT_ANY = -1;
constexpr esp_mqtt_event_id_t MQTT_EVENT_CONNECTED = 1;
constexpr esp_mqtt_event_id_t MQTT_EVENT_DISCONNECTED = 2;
constexpr esp_mqtt_event_id_t MQTT_EVENT_PUBLISHED = 3;
constexpr esp_mqtt_event_id_t MQTT_EVENT_DELETED = 4;
constexpr esp_mqtt_event_id_t MQTT_EVENT_ERROR = 5;
constexpr esp_mqtt_event_id_t MQTT_EVENT_SUBSCRIBED = 6;
constexpr esp_mqtt_event_id_t MQTT_EVENT_DATA = 7;
constexpr int MQTT_TRANSPORT_OVER_TCP = 1;
constexpr int MQTT_TRANSPORT_OVER_SSL = 2;

struct esp_mqtt_event_t {
    int msg_id = 0;
    struct { int connect_return_code = 0; }* error_handle = nullptr;
    esp_mqtt_client_handle_t client = nullptr;
    char* topic = nullptr;
    int topic_len = 0;
    char* data = nullptr;
    int data_len = 0, total_data_len = 0, current_data_offset = 0, qos = 0;
};
using esp_mqtt_event_handle_t = esp_mqtt_event_t*;
struct esp_mqtt_client_config_t {
    struct { struct { const char* hostname = nullptr; int port = 0; int transport = 0; } address;
        struct { const char* certificate = nullptr; size_t certificate_len = 0; bool skip_cert_common_name_check = false; } verification; } broker;
    struct { const char* username = nullptr; struct { const char* password = nullptr; } authentication; const char* client_id = nullptr; } credentials;
    struct { bool disable_auto_reconnect = false; } network;
    struct { size_t limit = 0; } outbox;
    struct { struct { const char* topic = nullptr; const char* msg = nullptr; int qos = 0; bool retain = false; } last_will; } session;
};
inline esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t*) { return reinterpret_cast<void*>(1); }
inline esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t, esp_mqtt_event_id_t, esp_event_handler_t, void*) { return ESP_OK; }
inline esp_err_t esp_mqtt_client_unregister_event(esp_mqtt_client_handle_t, esp_mqtt_event_id_t, esp_event_handler_t) { return ESP_OK; }
inline esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t) { return ESP_OK; }
inline esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t) { return ESP_OK; }
inline int esp_mqtt_client_enqueue(esp_mqtt_client_handle_t, const char*, const char*, int, int, int, bool) { return 1; }
inline int esp_mqtt_client_subscribe_single(esp_mqtt_client_handle_t, const char*, int) { return 1; }
inline esp_err_t esp_mqtt_client_reconnect(esp_mqtt_client_handle_t) { return ESP_OK; }
