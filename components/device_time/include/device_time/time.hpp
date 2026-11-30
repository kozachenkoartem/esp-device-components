#pragma once

#include <cstdint>
#include <mutex>
#include <optional>

namespace device_time {
struct Snapshot {
    uint64_t elapsed_ms = 0;
    std::optional<int64_t> timestamp_ms;
    std::optional<uint64_t> last_sync_age_ms;
};

class Clock {
public:
    virtual ~Clock() = default;
    virtual uint64_t elapsed_ms() const = 0;
    virtual int64_t utc_ms() const = 0;
};

class TimeState {
public:
    Snapshot snapshot(const Clock& clock) const;
    Snapshot snapshot_at(uint64_t elapsed_ms, int64_t utc_ms) const;
    void mark_synchronized_at(uint64_t elapsed_ms);
    void mark_available();
    void mark_setup_failed();
    void reset();
    bool available() const;
private:
    Snapshot snapshot_locked(uint64_t elapsed_ms, int64_t utc_ms) const;
    mutable std::mutex mutex_;
    bool available_ = false;
    bool synchronized_ = false;
    uint64_t last_sync_elapsed_ms_ = 0;
};
}
