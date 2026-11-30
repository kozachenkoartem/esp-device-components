#pragma once

#include <cstdint>

namespace device_ota {

enum class OtaHealthDecision { Wait, Confirm, Reject };

class OtaBootHealth {
public:
    OtaBootHealth(uint64_t started_ms, uint32_t required, uint64_t deadline_ms)
        : started_ms_(started_ms), required_(required), deadline_ms_(deadline_ms) {}
    void ready(uint32_t flags) { ready_ |= flags; }
    void fail() { failed_ = true; }
    OtaHealthDecision evaluate(uint64_t now_ms) const;

private:
    uint64_t started_ms_;
    uint32_t required_;
    uint64_t deadline_ms_;
    uint32_t ready_ = 0;
    bool failed_ = false;
};

}
