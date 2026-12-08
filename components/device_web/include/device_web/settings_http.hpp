#pragma once

#include "esp_http_server.h"
#include <cstdint>
#include <optional>
#include <string>

namespace device_web {

enum class TimeSaveResult { Ok, RestartRequired, Invalid, Busy, Failed };

struct TimeStatus {
    std::string server;
    bool available = false;
    bool synchronized = false;
    bool settings_error = false;
    bool reboot_required = false;
    std::optional<int64_t> utc_ms;
    std::optional<uint64_t> attempt_age_ms;
    std::optional<uint64_t> last_sync_age_ms;
};

class TimePort {
public:
    virtual ~TimePort() = default;
    virtual TimeStatus time_status() = 0;
    virtual TimeSaveResult save(const std::string& server) = 0;
    virtual void finish_response(bool sent) = 0;
};

struct MqttStatus {
    bool enabled = false;
    std::string host;
    uint16_t port = 1883;
    std::string username;
    bool password_configured = false;
    std::string topic_prefix;
    bool configured = false;
    bool connected = false;
    std::string last_error;
    uint64_t reconnect_count = 0;
    uint64_t delivery_errors = 0;
    uint64_t dropped = 0;
};

struct MqttUpdate {
    bool enabled = false;
    std::string host;
    uint16_t port = 0;
    std::string username;
    std::optional<std::string> password;
    std::string topic_prefix;
};

enum class MqttSaveResult { Ok, RestartRequired, Invalid, Busy, Failed };

class MqttPort {
public:
    virtual ~MqttPort() = default;
    virtual MqttStatus mqtt_status() = 0;
    virtual MqttSaveResult save(const MqttUpdate& update) = 0;
    virtual void finish_response(bool sent) = 0;
};

struct SettingsHttpConfig { size_t max_body_size; };

class SettingsHttp {
public:
    SettingsHttp(SettingsHttpConfig config, TimePort* time, MqttPort* mqtt) : config_(config), time_(time), mqtt_(mqtt) {}
    static bool handles(const std::string& path);
    esp_err_t handle(httpd_req_t* request, const std::string& path);

private:
    SettingsHttpConfig config_;
    TimePort* time_;
    MqttPort* mqtt_;
};

}
