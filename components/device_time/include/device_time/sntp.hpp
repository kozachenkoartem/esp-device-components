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
    bool reconfigure(const char* server);
    bool attempt_synchronized() const;
    uint64_t attempt_age_ms() const;
    Snapshot snapshot() const;
    bool available() const { return state_.available(); }
    TimeState& state() { return state_; }
private:
    enum class Phase { Idle, Starting, Active };
    SntpService() = default;
    ~SntpService() = default;
    static void sync_callback(timeval* value);
    bool start_locked(const char* server, bool preserve_time);
    std::mutex operation_mutex_;
    mutable std::mutex mutex_;
    Phase phase_ = Phase::Idle;
    bool attempt_synchronized_ = false;
    uint64_t attempt_started_ms_ = 0;
    std::string server_;
    TimeState state_;
};
}
