#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace device_mqtt {
enum class Error { None, InvalidConfiguration, ClientRejected, BrokerRejected, ConnectionLost, NoticeOverflow, OutboxDeleted, InflightTimeout };
enum class StartResult { Accepted, Invalid, Rejected };
enum class PublishResult { Accepted, Invalid, QueueFull, Stopped };
enum class Transport { Tcp };

struct EspMqttConfig {
    Transport transport = Transport::Tcp;
    size_t outbox_capacity_bytes = 0;
    std::string lwt_topic;
    std::string lwt_payload;
    bool auto_reconnect = true;
    bool report_deleted_messages = true;
};

struct Config {
    std::string host;
    uint16_t port;
    std::string username;
    std::string password;
    std::string client_id;
    std::string lwt_topic;
    std::string lwt_payload;
    size_t queue_capacity;
    size_t inflight_capacity;
    uint32_t inflight_timeout_seconds = 30;
    size_t outbox_capacity_bytes = 4096;
    Transport transport = Transport::Tcp;
};

EspMqttConfig esp_config(const Config& config);

struct EnqueueResult {
    PublishResult result;
    int message_id = 0;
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
    uint32_t notice_overflows = 0;
    uint32_t delivered = 0;
    uint32_t dropped = 0;
};
}
