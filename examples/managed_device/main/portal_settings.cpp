#include "portal_settings.hpp"

#include "device_time/server.hpp"
#include "device_time/sntp.hpp"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <utility>

namespace managed_example {
namespace {
constexpr char kTimeKey[] = "time_server";
constexpr char kMqttKey[] = "mqtt_settings";
constexpr uint32_t kRestartStack = 4096;
constexpr UBaseType_t kRestartPriority = 4;

void notify(void* task, device_web::RestartCommand command)
{
    xTaskNotify(static_cast<TaskHandle_t>(task), static_cast<uint32_t>(command), eSetValueWithOverwrite);
}
}

PortalSettings::PortalSettings(device_storage::KeyValueStore& storage, device_network::NetworkOwner& network,
                               device_web::RestartPolicy& restart, std::string hostname)
    : storage_(storage), network_(network), restart_(restart), hostname_(std::move(hostname)), mqtt_client_id_(hostname_) {}

bool PortalSettings::set_mqtt_event_tap(device_mqtt::EspMqttEventTap* tap)
{
    return mqtt_port_.set_event_tap(tap);
}

bool PortalSettings::set_mqtt_diagnostic_role(device_mqtt::EspMqttPort::DiagnosticRole role)
{
    return mqtt_port_.set_diagnostic_role(role);
}

void PortalSettings::set_mqtt_client_id(std::string client_id)
{
    mqtt_client_id_ = std::move(client_id);
}

void PortalSettings::require_mqtt_tls(std::string ca_certificate)
{
    mqtt_tls_required_ = true;
    mqtt_ca_certificate_ = std::move(ca_certificate);
}

bool PortalSettings::save_verified(const char* key, const std::vector<uint8_t>& value)
{
    if (storage_.put(key, value) != device_storage::Result::Ok) return false;
    std::vector<uint8_t> observed;
    return storage_.get(key, &observed) == device_storage::Result::Ok && observed == value;
}

void PortalSettings::start()
{
    std::vector<uint8_t> bytes;
    auto result = storage_.get(kTimeKey, &bytes);
    if (result == device_storage::Result::Ok) {
        time_server_.assign(bytes.begin(), bytes.end());
        if (!device_time::valid_server(time_server_)) time_error_ = time_storage_error_ = true;
    } else if (result != device_storage::Result::NotFound) time_error_ = time_storage_error_ = true;
    if (!time_error_ && !device_time::SntpService::instance().start(time_server_.c_str())) time_error_ = true;

    bytes.clear();
    result = storage_.get(kMqttKey, &bytes);
    if (result == device_storage::Result::Ok) mqtt_error_ = mqtt_storage_error_ = !decode_mqtt_settings(bytes, &mqtt_);
    else if (result != device_storage::Result::NotFound) mqtt_error_ = mqtt_storage_error_ = true;
    if (mqtt_start_blocked_ || (mqtt_connection_required_ && !mqtt_.enabled) ||
        (mqtt_identity_required_ && mqtt_.enabled && (mqtt_.username.empty() || mqtt_.password.empty()))) mqtt_error_ = true;
    if (!mqtt_error_ && mqtt_.enabled) {
        mqtt_start_gate_.arm(mqtt_tls_required_);
        start_mqtt_if_ready();
    }
}

void PortalSettings::start_mqtt_if_ready()
{
    if (!mqtt_start_gate_.take(device_time::SntpService::instance().attempt_synchronized())) return;
    device_mqtt::Config config{mqtt_.host, mqtt_.port, mqtt_.username, mqtt_.password,
        mqtt_client_id_, mqtt_.topic_prefix + "/availability", "{\"status\":\"offline\"}", 8, 8};
    if (mqtt_tls_required_) {
        config.transport = device_mqtt::Transport::Tls;
        config.ca_certificate = mqtt_ca_certificate_;
    }
    if (!mqtt_worker_.start(mqtt_client_) || mqtt_client_.start(config) != device_mqtt::StartResult::Accepted) {
        std::lock_guard<std::mutex> guard(mutex_);
        mqtt_error_ = true;
    }
}

void PortalSettings::poll()
{
    start_mqtt_if_ready();
    availability_.poll(mqtt_client_, mqtt_.topic_prefix + "/availability",
                       static_cast<uint64_t>(esp_timer_get_time() / 1000));
}

bool PortalSettings::publish_state(const std::string& payload)
{
    std::lock_guard<std::mutex> guard(mutex_);
    if (!mqtt_.enabled || !mqtt_client_.diagnostics().connected) return false;
    return mqtt_client_.publish({mqtt_.topic_prefix + "/state", payload, true, 1}) == device_mqtt::PublishResult::Accepted;
}

device_web::TimeStatus PortalSettings::time_status()
{
    std::lock_guard<std::mutex> guard(mutex_);
    auto& service = device_time::SntpService::instance();
    const auto snapshot = service.snapshot();
    return {time_server_, service.available(), service.attempt_synchronized(), time_error_, false,
            snapshot.timestamp_ms, service.attempt_age_ms(), snapshot.last_sync_age_ms};
}

device_web::TimeSaveResult PortalSettings::save(const std::string& server)
{
    if (!device_time::valid_server(server)) return device_web::TimeSaveResult::Invalid;
    std::lock_guard<std::mutex> guard(mutex_);
    if (time_storage_error_) return device_web::TimeSaveResult::Failed;
    if (restart_pending_ || !network_.begin_background_work()) return device_web::TimeSaveResult::Busy;
    const std::vector<uint8_t> bytes(server.begin(), server.end());
    const bool saved = save_verified(kTimeKey, bytes);
    if (!saved) time_storage_error_ = true;
    if (saved) time_server_ = server;
    const bool applied = saved && device_time::SntpService::instance().reconfigure(server.c_str());
    time_error_ = !applied;
    network_.end_background_work();
    return applied ? device_web::TimeSaveResult::Ok : device_web::TimeSaveResult::Failed;
}

device_web::MqttStatus PortalSettings::mqtt_status()
{
    std::lock_guard<std::mutex> guard(mutex_);
    const auto stats = mqtt_client_.diagnostics();
    const auto error = mqtt_error_ ? "unavailable" : stats.last_error == device_mqtt::Error::None ? "none" : "mqtt_error";
    return {mqtt_.enabled, mqtt_.host, mqtt_.port, mqtt_.username, !mqtt_.password.empty(),
            mqtt_.topic_prefix, stats.configured, stats.connected, error,
            stats.reconnect_count, stats.delivery_errors, stats.dropped};
}

device_web::MqttSaveResult PortalSettings::save(const device_web::MqttUpdate& update)
{
    std::lock_guard<std::mutex> guard(mutex_);
    if (restart_pending_) return device_web::MqttSaveResult::Busy;
    if (mqtt_storage_error_) return device_web::MqttSaveResult::Failed;
    MqttSettings next{update.enabled, update.host, update.port, update.username,
                      update.password.value_or(mqtt_.password), update.topic_prefix};
    if (!valid_mqtt_settings(next)) return device_web::MqttSaveResult::Invalid;
    network_hold_ = network_.begin_hold();
    if (!network_hold_) return device_web::MqttSaveResult::Busy;
    TaskHandle_t task = nullptr;
    if (xTaskCreate(device_web::restart_task, "mqtt_cfg_restart", kRestartStack, &restart_,
                    kRestartPriority, &task) != pdPASS) {
        network_.end_hold(network_hold_);
        network_hold_ = 0;
        return device_web::MqttSaveResult::Failed;
    }
    if (!save_verified(kMqttKey, encode_mqtt_settings(next))) {
        notify(task, device_web::RestartCommand::Cancel);
        network_.end_hold(network_hold_);
        network_hold_ = 0;
        mqtt_error_ = mqtt_storage_error_ = true;
        return device_web::MqttSaveResult::Failed;
    }
    restart_task_ = task;
    restart_pending_ = true;
    notify(restart_task_, device_web::RestartCommand::Finalized);
    return device_web::MqttSaveResult::RestartRequired;
}

void PortalSettings::finish_response(bool)
{
    std::lock_guard<std::mutex> guard(mutex_);
    if (restart_pending_) notify(restart_task_, device_web::RestartCommand::ResponseSent);
}
}
