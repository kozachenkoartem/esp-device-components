#include <device_mqtt/client.hpp>

#include "esp_err.h"
#include "mqtt_client.h"

namespace device_mqtt {
struct EspMqttPort::State {
    esp_mqtt_client_handle_t client = nullptr;
    Listener* listener = nullptr;
};

namespace {
void event_handler(void* argument, esp_event_base_t, int32_t event_id, void* event_data)
{
    auto& state = *static_cast<EspMqttPort::State*>(argument);
    const auto* event = static_cast<const esp_mqtt_event_handle_t>(event_data);
    switch (event_id) {
    case MQTT_EVENT_CONNECTED: state.listener->on_connected(); break;
    case MQTT_EVENT_DISCONNECTED: state.listener->on_disconnected(); break;
    case MQTT_EVENT_PUBLISHED: state.listener->on_published(event->msg_id); break;
    case MQTT_EVENT_DELETED: state.listener->on_deleted(event->msg_id); break;
    case MQTT_EVENT_ERROR:
        state.listener->on_error(event->error_handle && event->error_handle->connect_return_code ? Error::BrokerRejected
                                                                                                   : Error::ConnectionLost);
        break;
    default: break;
    }
}
}

EspMqttPort::EspMqttPort() : state_(new State) {}

EspMqttPort::~EspMqttPort()
{
    // Успешно запущенный клиент принадлежит приложению до аппаратной перезагрузки.
    delete state_;
}

StartResult EspMqttPort::start(const Config& config, Listener& listener)
{
    if (state_->client) return StartResult::Rejected;

    esp_mqtt_client_config_t native{};
    native.broker.address.hostname = config.host.c_str();
    native.broker.address.port = config.port;
    native.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
    native.credentials.username = config.username.empty() ? nullptr : config.username.c_str();
    native.credentials.authentication.password = config.password.empty() ? nullptr : config.password.c_str();
    native.credentials.client_id = config.client_id.c_str();
    native.outbox.limit = config.outbox_capacity_bytes;
    native.session.last_will.topic = config.lwt_topic.c_str();
    native.session.last_will.msg = config.lwt_payload.c_str();
    native.session.last_will.qos = 1;
    native.session.last_will.retain = true;

    state_->client = esp_mqtt_client_init(&native);
    if (!state_->client) return StartResult::Rejected;
    state_->listener = &listener;
    if (esp_mqtt_client_register_event(state_->client, MQTT_EVENT_ANY, event_handler, state_) != ESP_OK) {
        esp_mqtt_client_destroy(state_->client);
        state_->client = nullptr;
        state_->listener = nullptr;
        return StartResult::Rejected;
    }
    if (esp_mqtt_client_start(state_->client) != ESP_OK) {
        esp_mqtt_client_unregister_event(state_->client, MQTT_EVENT_ANY, event_handler);
        esp_mqtt_client_destroy(state_->client);
        state_->client = nullptr;
        state_->listener = nullptr;
        return StartResult::Rejected;
    }
    return StartResult::Accepted;
}

EnqueueResult EspMqttPort::enqueue(const PublishRequest& request)
{
    const int message_id = esp_mqtt_client_enqueue(state_->client, request.topic.c_str(), request.payload.data(),
                                                   request.payload.size(), 1, request.retain, true);
    return {message_id == -2 ? PublishResult::QueueFull : message_id < 0 ? PublishResult::Stopped : PublishResult::Accepted,
            message_id > 0 ? message_id : 0};
}
}
