#pragma once

#include <device_mqtt/types.hpp>

#include <cstdint>

namespace device_mqtt {
class MqttPort {
public:
    class Listener {
    public:
        virtual ~Listener() = default;
        virtual void on_connected(uint64_t generation) = 0;
        virtual void on_error(uint64_t generation, Error error) = 0;
    };

    virtual ~MqttPort() = default;
    virtual StartResult start(const Config& config, Listener& listener, uint64_t generation) = 0;
    virtual void stop() = 0;
    virtual PublishResult enqueue(const PublishRequest& request) = 0;
};

class Client final : private MqttPort::Listener {
public:
    explicit Client(MqttPort& port) : port_(port) {}

    StartResult start(const Config& config)
    {
        if (!valid(config)) return StartResult::Invalid;
        if (started_) port_.stop();
        ++generation_;
        started_ = true;
        diagnostics_.configured = true;
        diagnostics_.connected = false;
        diagnostics_.last_error = Error::None;
        const StartResult result = port_.start(config, *this, generation_);
        if (result != StartResult::Accepted) {
            diagnostics_.last_error = Error::ClientRejected;
            diagnostics_.connected = false;
            started_ = false;
            return result;
        }
        return result;
    }

    void stop()
    {
        if (!started_) return;
        port_.stop();
        started_ = false;
        diagnostics_.connected = false;
    }

    PublishResult publish(const PublishRequest& request)
    {
        if (!valid(request)) return PublishResult::Invalid;
        if (!started_) return PublishResult::Stopped;
        const PublishResult result = port_.enqueue(request);
        if (result == PublishResult::QueueFull) ++diagnostics_.delivery_errors;
        return result;
    }

    Diagnostics diagnostics() const { return diagnostics_; }

private:
    static bool valid_utf8(const std::string& value)
    {
        for (size_t index = 0; index < value.size();) {
            const auto byte = static_cast<unsigned char>(value[index]);
            if (byte < 0x80) {
                if (byte == 0) return false;
                ++index;
                continue;
            }
            size_t length = 0;
            if (byte >= 0xc2 && byte <= 0xdf) length = 2;
            else if (byte >= 0xe0 && byte <= 0xef) length = 3;
            else if (byte >= 0xf0 && byte <= 0xf4) length = 4;
            else return false;
            if (index + length > value.size()) return false;
            for (size_t offset = 1; offset < length; ++offset) {
                if ((static_cast<unsigned char>(value[index + offset]) & 0xc0) != 0x80) return false;
            }
            if ((byte == 0xe0 && static_cast<unsigned char>(value[index + 1]) < 0xa0) ||
                (byte == 0xed && static_cast<unsigned char>(value[index + 1]) >= 0xa0) ||
                (byte == 0xf0 && static_cast<unsigned char>(value[index + 1]) < 0x90) ||
                (byte == 0xf4 && static_cast<unsigned char>(value[index + 1]) >= 0x90)) return false;
            index += length;
        }
        return true;
    }

    static bool valid_string(const std::string& value, size_t maximum, bool empty_allowed = false)
    {
        return (empty_allowed || !value.empty()) && value.size() <= maximum && valid_utf8(value);
    }

    static bool valid(const Config& config)
    {
        return valid_string(config.host, 255) && config.port != 0 && valid_string(config.username, 128, true) &&
               valid_string(config.password, 256, true) && valid_string(config.client_id, 128) &&
               valid_topic(config.lwt_topic) && valid_string(config.lwt_payload, 1024) &&
               config.reconnect.initial_delay_seconds != 0 &&
               config.reconnect.initial_delay_seconds <= config.reconnect.maximum_delay_seconds &&
               config.queue_capacity != 0 && config.inflight_capacity != 0;
    }

    static bool valid(const PublishRequest& request)
    {
        return request.qos == 1 && valid_topic(request.topic) && valid_string(request.payload, 1024);
    }

    static bool valid_topic(const std::string& value)
    {
        return valid_string(value, 256) && value.find_first_of("#+") == std::string::npos;
    }

    void on_connected(uint64_t generation) override
    {
        if (generation == generation_ && started_) diagnostics_.connected = true;
    }

    void on_error(uint64_t generation, Error error) override
    {
        if (generation == generation_ && started_) {
            diagnostics_.last_error = error;
            ++diagnostics_.delivery_errors;
        }
    }

    MqttPort& port_;
    Diagnostics diagnostics_;
    uint64_t generation_ = 0;
    bool started_ = false;
};
}
