#include "device_time/time.hpp"

namespace device_time {
Snapshot TimeState::snapshot_locked(uint64_t elapsed_ms, int64_t utc_ms) const
{
    Snapshot result;
    result.elapsed_ms = elapsed_ms;
    if (synchronized_) {
        result.timestamp_ms = utc_ms;
        result.last_sync_age_ms = elapsed_ms >= last_sync_elapsed_ms_ ? elapsed_ms - last_sync_elapsed_ms_ : 0;
    }
    return result;
}

Snapshot TimeState::snapshot(const Clock& clock) const
{
    const auto elapsed = clock.elapsed_ms();
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_locked(elapsed, synchronized_ ? clock.utc_ms() : 0);
}

Snapshot TimeState::snapshot_at(uint64_t elapsed_ms, int64_t utc_ms) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_locked(elapsed_ms, utc_ms);
}

void TimeState::mark_synchronized_at(uint64_t elapsed_ms)
{
    std::lock_guard<std::mutex> lock(mutex_);
    available_ = true;
    synchronized_ = true;
    last_sync_elapsed_ms_ = elapsed_ms;
}

void TimeState::mark_available()
{
    std::lock_guard<std::mutex> lock(mutex_);
    available_ = true;
}

void TimeState::mark_setup_failed()
{
    std::lock_guard<std::mutex> lock(mutex_);
    available_ = false;
}

void TimeState::reset()
{
    std::lock_guard<std::mutex> lock(mutex_);
    available_ = false;
    synchronized_ = false;
    last_sync_elapsed_ms_ = 0;
}

bool TimeState::available() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return available_;
}
}
