#pragma once

#include "esp_err.h"
#include "mqtt_client.h"

namespace device_mqtt {
using EspMqttEventHandler = void (*)(void*, esp_event_base_t, int32_t, void*);

class EspMqttSdk {
public:
    virtual ~EspMqttSdk() = default;
    virtual esp_mqtt_client_handle_t init(const esp_mqtt_client_config_t& config) = 0;
    virtual esp_err_t register_event(esp_mqtt_client_handle_t client, esp_mqtt_event_id_t event,
                                     EspMqttEventHandler handler, void* argument) = 0;
    virtual esp_err_t unregister_event(esp_mqtt_client_handle_t client, esp_mqtt_event_id_t event,
                                       EspMqttEventHandler handler) = 0;
    virtual esp_err_t start(esp_mqtt_client_handle_t client) = 0;
    virtual esp_err_t destroy(esp_mqtt_client_handle_t client) = 0;
    virtual int enqueue(esp_mqtt_client_handle_t client, const char* topic, const char* data, int length,
                        int qos, int retain, bool store) = 0;
};
}
