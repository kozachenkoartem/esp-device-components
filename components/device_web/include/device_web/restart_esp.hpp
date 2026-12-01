#pragma once

#include <cstdint>

namespace device_web {
enum class RestartCommand : uint32_t { Finalized = 1, Cancel = 2, ResponseSent = 3 };
struct RestartPolicy {
    bool (*prepare)(void* context);
    void* context;
    uint32_t response_timeout_ms;
    uint32_t response_drain_ms;
    uint32_t retry_delay_ms;
};
void restart_task(void* context);
}
