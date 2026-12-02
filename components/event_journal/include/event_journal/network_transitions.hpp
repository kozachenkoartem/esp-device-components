#pragma once

#include <cstdint>

namespace event_journal {
enum class NetworkTransition { None, Lost, Restored };

class NetworkTransitions {
public:
    NetworkTransitions(uint64_t settle_ms, uint64_t minimum_interval_ms)
        : settle_ms_(settle_ms), minimum_interval_ms_(minimum_interval_ms) {}

    NetworkTransition observe(bool connected, bool intentional, uint64_t now)
    {
        if (intentional) {
            pending_ = false;
            return NetworkTransition::None;
        }
        if (!baseline_) {
            if (connected) { baseline_ = true; connected_ = true; }
            return NetworkTransition::None;
        }
        if (connected == connected_) {
            pending_ = false;
            return NetworkTransition::None;
        }
        if (!pending_ || now < pending_since_) {
            pending_ = true;
            pending_since_ = now;
        }
        if (now - pending_since_ < settle_ms_ ||
            (emitted_ && (now < last_emitted_ || now - last_emitted_ < minimum_interval_ms_)))
            return NetworkTransition::None;
        connected_ = connected;
        pending_ = false;
        emitted_ = true;
        last_emitted_ = now;
        return connected ? NetworkTransition::Restored : NetworkTransition::Lost;
    }
private:
    uint64_t settle_ms_;
    uint64_t minimum_interval_ms_;
    uint64_t pending_since_ = 0;
    uint64_t last_emitted_ = 0;
    bool baseline_ = false;
    bool connected_ = false;
    bool pending_ = false;
    bool emitted_ = false;
};
}
