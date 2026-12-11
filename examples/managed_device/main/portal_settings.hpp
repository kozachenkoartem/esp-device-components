#pragma once

#include "device_mqtt/client.hpp"
#include "device_network/owner.hpp"
#include "device_storage/kv.hpp"
#include "device_web/restart_esp.hpp"
#include "device_web/settings_http.hpp"
#include "mqtt_settings.hpp"
#include "availability.hpp"

#include <mutex>
#include <string>
#include <vector>

namespace managed_example {
class PortalSettings final : public device_web::TimePort, public device_web::MqttPort {
public:
    PortalSettings(device_storage::KeyValueStore& storage, device_network::NetworkOwner& network,
                   device_web::RestartPolicy& restart, std::string hostname);
    void start();
    void poll();
    bool publish_state(const std::string& payload);
    device_web::TimeStatus time_status() override;
    device_web::TimeSaveResult save(const std::string& server) override;
    device_web::MqttStatus mqtt_status() override;
    device_web::MqttSaveResult save(const device_web::MqttUpdate& update) override;
    void finish_response(bool sent) override;

private:
    bool save_verified(const char* key, const std::vector<uint8_t>& value);

    device_storage::KeyValueStore& storage_;
    device_network::NetworkOwner& network_;
    device_web::RestartPolicy& restart_;
    std::string hostname_;
    device_mqtt::EspMqttPort mqtt_port_;
    device_mqtt::EspMqttWorker mqtt_worker_;
    device_mqtt::Client mqtt_client_{mqtt_port_, mqtt_worker_};
    std::mutex mutex_;
    MqttSettings mqtt_;
    std::string time_server_ = "pool.ntp.org";
    bool time_error_ = false;
    bool time_storage_error_ = false;
    bool mqtt_error_ = false;
    bool mqtt_storage_error_ = false;
    Availability availability_;
    bool restart_pending_ = false;
    void* restart_task_ = nullptr;
    uint32_t network_hold_ = 0;
};
}
