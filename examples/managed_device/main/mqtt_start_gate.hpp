#pragma once

namespace managed_example {
class MqttStartGate {
public:
    void arm(bool wait_for_time) { pending_ = true; wait_for_time_ = wait_for_time; }
    bool take(bool time_synchronized)
    {
        if (!pending_ || (wait_for_time_ && !time_synchronized)) return false;
        pending_ = false;
        return true;
    }
private:
    bool pending_ = false;
    bool wait_for_time_ = false;
};
}
