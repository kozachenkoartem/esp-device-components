#pragma once

#include "device_mqtt/types.hpp"

#include <cstdint>
#include <string>

namespace managed_example {
class Availability {
public:
    template <typename Client>
    void poll(Client& client, const std::string& topic, uint64_t now_ms)
    {
        const auto status = client.diagnostics();
        if (pending_) {
            const auto outcome = client.consume_completion(pending_);
            if (outcome == device_mqtt::Completion::Pending) return;
            if (outcome == device_mqtt::Completion::Delivered && status.connected &&
                pending_generation_ == status.connection_generation) {
                delivered_generation_ = pending_generation_;
            } else {
                retry_at_ms_ = now_ms + kRetryMs;
            }
            pending_ = 0;
        }
        if (!status.connected || !status.connection_generation ||
            status.connection_generation == delivered_generation_ || now_ms < retry_at_ms_) return;
        if (++next_correlation_ == 0) ++next_correlation_;
        const device_mqtt::PublishRequest online{topic, "{\"status\":\"online\"}", true, 1, next_correlation_};
        if (client.publish(online) == device_mqtt::PublishResult::Accepted) {
            pending_ = next_correlation_;
            pending_generation_ = status.connection_generation;
        } else {
            retry_at_ms_ = now_ms + kRetryMs;
        }
    }

private:
    static constexpr uint64_t kRetryMs = 5000;
    uint64_t delivered_generation_ = 0;
    uint64_t pending_generation_ = 0;
    uint64_t retry_at_ms_ = 0;
    uint32_t pending_ = 0;
    uint32_t next_correlation_ = 0;
};
}
