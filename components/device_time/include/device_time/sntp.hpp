#pragma once

#include "device_time/time.hpp"
#include <mutex>
#include <string>

struct timeval;

namespace device_time {
// Один экземпляр и его данные живут до завершения процесса.
class SntpService final {
public:
    static constexpr char kDefaultServer[] = "pool.ntp.org";
    static SntpService& instance();
    SntpService(const SntpService&) = delete;
    SntpService& operator=(const SntpService&) = delete;
    bool start(const char* server = kDefaultServer);
    Snapshot snapshot() const;
    bool available() const { return state_.available(); }
    TimeState& state() { return state_; }
private:
    enum class Phase { Idle, Starting, Active };
    SntpService() = default;
    ~SntpService() = default;
    static void sync_callback(timeval* value);
    mutable std::mutex mutex_;
    Phase phase_ = Phase::Idle;
    std::string server_;
    TimeState state_;
};
}
