#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace device_mqtt {
enum class Error { None, InvalidConfiguration, ClientRejected };
enum class StartResult { Accepted, Invalid, Rejected };
enum class PublishResult { Accepted, Invalid, QueueFull, Stopped };

struct ReconnectPolicy {
    uint32_t initial_delay_seconds;
    uint32_t maximum_delay_seconds;
};

struct Config {
    std::string host;
    uint16_t port;
    std::string username;
    std::string password;
    std::string client_id;
    std::string lwt_topic;
    std::string lwt_payload;
    ReconnectPolicy reconnect;
    size_t queue_capacity;
    size_t inflight_capacity;
};

struct PublishRequest {
    std::string topic;
    std::string payload;
    bool retain;
    uint8_t qos;
};

struct Diagnostics {
    bool configured = false;
    bool connected = false;
    Error last_error = Error::None;
    uint32_t reconnect_count = 0;
    uint32_t delivery_errors = 0;
};
}
