#include "device_time/time.hpp"
#include "device_time/server.hpp"

#include <cstdlib>

namespace {
void require(bool value) { if (!value) std::abort(); }
class Clock final : public device_time::Clock {
public:
    uint64_t elapsed_ms() const override { return elapsed; }
    int64_t utc_ms() const override { return utc; }
    uint64_t elapsed = 100;
    int64_t utc = 1700000000000;
};
}

int main()
{
    require(device_time::valid_server("192.0.2.123"));
    require(device_time::valid_server("pool.ntp.org"));
    require(!device_time::valid_server("") && !device_time::valid_server("host..example"));
    require(!device_time::valid_server("http://clock") && !device_time::valid_server("clock bad"));
    require(!device_time::valid_server(std::string("clock\0bad", 9)));
    device_time::TimeState state;
    Clock clock;
    require(!state.available());
    auto before = state.snapshot(clock);
    require(before.elapsed_ms == 100 && !before.timestamp_ms && !before.last_sync_age_ms);
    state.mark_synchronized_at(100);
    auto synced = state.snapshot(clock);
    require(state.available() && synced.timestamp_ms == clock.utc && synced.last_sync_age_ms == 0);
    clock.elapsed = 2100;
    clock.utc -= 5000;
    auto held = state.snapshot(clock);
    require(held.timestamp_ms == clock.utc && held.last_sync_age_ms == 2000);
    auto reversed = state.snapshot_at(50, clock.utc);
    require(reversed.last_sync_age_ms == 0);
    state.mark_setup_failed();
    require(!state.available() && state.snapshot(clock).timestamp_ms == clock.utc &&
            state.snapshot(clock).last_sync_age_ms == 2000);
    state.reset();
    require(!state.available() && !state.snapshot(clock).timestamp_ms);
}
