#include <device_mqtt/client.hpp>

#include "esp_err.h"
#include "mqtt_client.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

namespace device_mqtt {
namespace {
class NativeEspMqttSdk final : public EspMqttSdk {
public:
    esp_mqtt_client_handle_t init(const esp_mqtt_client_config_t& config) override { return esp_mqtt_client_init(&config); }
    esp_err_t register_event(esp_mqtt_client_handle_t client, esp_mqtt_event_id_t event,
                             EspMqttEventHandler handler, void* argument) override
    { return esp_mqtt_client_register_event(client, event, handler, argument); }
    esp_err_t unregister_event(esp_mqtt_client_handle_t client, esp_mqtt_event_id_t event,
                               EspMqttEventHandler handler) override
    { return esp_mqtt_client_unregister_event(client, event, handler); }
    esp_err_t start(esp_mqtt_client_handle_t client) override { return esp_mqtt_client_start(client); }
    esp_err_t destroy(esp_mqtt_client_handle_t client) override { return esp_mqtt_client_destroy(client); }
    int enqueue(esp_mqtt_client_handle_t client, const char* topic, const char* data, int length, int qos,
                int retain, bool store) override
    { return esp_mqtt_client_enqueue(client, topic, data, length, qos, retain, store); }
};
NativeEspMqttSdk kNativeEspMqttSdk;
}
struct EspMqttPort::State {
    esp_mqtt_client_handle_t client = nullptr;
    Listener* listener = nullptr;
    EspMqttSdk* sdk = nullptr;
    EspMqttEventTap* tap = nullptr;
    std::string ca_certificate;
    EspMqttPort::DiagnosticRole role = EspMqttPort::DiagnosticRole::Generic;
};

namespace {
void event_handler(void* argument, esp_event_base_t, int32_t event_id, void* event_data)
{
    auto& state = *static_cast<EspMqttPort::State*>(argument);
    const auto* event = static_cast<const esp_mqtt_event_t*>(event_data);
    switch (event_id) {
    case MQTT_EVENT_CONNECTED: state.listener->on_connected(); break;
    case MQTT_EVENT_DISCONNECTED: state.listener->on_disconnected(); break;
    case MQTT_EVENT_PUBLISHED: state.listener->on_published(event->msg_id); break;
    case MQTT_EVENT_DELETED: state.listener->on_deleted(event->msg_id); break;
    case MQTT_EVENT_ERROR:
#ifdef ESP_PLATFORM
        if (event && event->error_handle) {
            const auto& error = *event->error_handle;
            const char* role = state.role == EspMqttPort::DiagnosticRole::Weather ? "weather" :
                               state.role == EspMqttPort::DiagnosticRole::Screen ? "screen" :
                               state.role == EspMqttPort::DiagnosticRole::Shared ? "shared" : "generic";
            if (error.error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
                ESP_LOGW("mqtt_diag", "role=%s type=%d tls=%d stack=%d cert_flags=0x%x errno=%d heap=%u min=%u largest=%u",
                         role, static_cast<int>(error.error_type), static_cast<int>(error.esp_tls_last_esp_err),
                         error.esp_tls_stack_err, static_cast<unsigned>(error.esp_tls_cert_verify_flags),
                         error.esp_transport_sock_errno, static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                         static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT)),
                         static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            } else {
                ESP_LOGW("mqtt_diag", "role=%s type=%d heap=%u min=%u largest=%u", role,
                         static_cast<int>(error.error_type), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                         static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT)),
                         static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            }
        }
#endif
        state.listener->on_error(event && event->error_handle && event->error_handle->connect_return_code ? Error::BrokerRejected
                                                                                                   : Error::ConnectionLost);
        break;
    default: break;
    }
    if (state.tap) state.tap->on_mqtt_event(event_id, event);
}
}

EspMqttPort::EspMqttPort() : EspMqttPort(kNativeEspMqttSdk) {}
EspMqttPort::EspMqttPort(EspMqttSdk& sdk) : state_(new State) { state_->sdk = &sdk; }

EspMqttPort::~EspMqttPort()
{
    // Успешно запущенный клиент принадлежит приложению до аппаратной перезагрузки.
    delete state_;
}

bool EspMqttPort::set_event_tap(EspMqttEventTap* tap)
{
    if (state_->client) return false;
    state_->tap = tap;
    return true;
}

bool EspMqttPort::set_diagnostic_role(DiagnosticRole role)
{
    if (state_->client) return false;
    state_->role = role;
    return true;
}

StartResult EspMqttPort::start(const Config& config, Listener& listener)
{
    if (state_->client) return StartResult::Rejected;
    if (config.transport != Transport::Tcp && config.transport != Transport::Tls) return StartResult::Rejected;
    if (config.transport == Transport::Tls &&
        (config.ca_certificate.empty() || config.ca_certificate.find('\0') != std::string::npos)) return StartResult::Rejected;

    esp_mqtt_client_config_t native{};
    native.broker.address.hostname = config.host.c_str();
    native.broker.address.port = config.port;
    native.broker.address.transport = config.transport == Transport::Tls ? MQTT_TRANSPORT_OVER_SSL : MQTT_TRANSPORT_OVER_TCP;
    if (config.transport == Transport::Tls) {
        state_->ca_certificate = config.ca_certificate;
        native.broker.verification.certificate = state_->ca_certificate.c_str();
    }
    native.credentials.username = config.username.empty() ? nullptr : config.username.c_str();
    native.credentials.authentication.password = config.password.empty() ? nullptr : config.password.c_str();
    native.credentials.client_id = config.client_id.c_str();
    native.network.disable_auto_reconnect = false;
    native.outbox.limit = config.outbox_capacity_bytes;
    native.session.last_will.topic = config.lwt_topic.c_str();
    native.session.last_will.msg = config.lwt_payload.c_str();
    native.session.last_will.qos = 1;
    native.session.last_will.retain = true;

    state_->client = state_->sdk->init(native);
    if (!state_->client) return StartResult::Rejected;
    state_->listener = &listener;
    if (state_->sdk->register_event(state_->client, MQTT_EVENT_ANY, event_handler, state_) != ESP_OK) {
        state_->sdk->destroy(state_->client);
        state_->client = nullptr;
        state_->listener = nullptr;
        return StartResult::Rejected;
    }
    if (state_->sdk->start(state_->client) != ESP_OK) {
        state_->sdk->unregister_event(state_->client, MQTT_EVENT_ANY, event_handler);
        state_->sdk->destroy(state_->client);
        state_->client = nullptr;
        state_->listener = nullptr;
        return StartResult::Rejected;
    }
    return StartResult::Accepted;
}

EnqueueResult EspMqttPort::enqueue(const PublishRequest& request)
{
    const int message_id = state_->sdk->enqueue(state_->client, request.topic.c_str(), request.payload.data(),
                                                request.payload.size(), 1, request.retain, true);
    return {message_id == -2 ? PublishResult::QueueFull : message_id < 0 ? PublishResult::Stopped : PublishResult::Accepted,
            message_id > 0 ? message_id : 0};
}

#ifdef ESP_PLATFORM
struct EspMqttWorker::State {
    TaskHandle_t task = nullptr;
    Client* client = nullptr;
};

namespace {
void worker_entry(void* argument)
{
    auto& state = *static_cast<EspMqttWorker::State*>(argument);
    for (;;) {
        state.client->run(static_cast<uint64_t>(esp_timer_get_time() / 1000));
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
}
}

EspMqttWorker::EspMqttWorker() : state_(new State) {}
EspMqttWorker::~EspMqttWorker() { delete state_; }
bool EspMqttWorker::start(Client& client)
{
    if (state_->task) return false;
    state_->client = &client;
    return xTaskCreate(worker_entry, "device_mqtt", 4096, state_, 5, &state_->task) == pdPASS;
}
void EspMqttWorker::wake()
{
    if (state_->task) xTaskNotifyGive(state_->task);
}
#endif
}
