#include "device_time/sntp.hpp"

#include <sys/time.h>
#include "esp_err.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_timer.h"

namespace device_time {
namespace {
constexpr char kLogTag[] = "device_time";
class EspClock final : public Clock {
public:
    uint64_t elapsed_ms() const override { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }
    int64_t utc_ms() const override
    {
        timeval value{};
        gettimeofday(&value, nullptr);
        return static_cast<int64_t>(value.tv_sec) * 1000 + value.tv_usec / 1000;
    }
};
}

SntpService& SntpService::instance()
{
    static SntpService service;
    return service;
}

bool SntpService::start(const char* server)
{
    if (!server || !*server) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (phase_ == Phase::Active) return server_ == server;
        if (phase_ == Phase::Starting) return false;
        server_ = server;
        state_.reset();
        phase_ = Phase::Starting;
    }
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(server_.c_str());
    config.wait_for_sync = false;
    config.sync_cb = sync_callback;
    const auto result = esp_sntp_enabled() ? ESP_ERR_INVALID_STATE : esp_netif_sntp_init(&config);
    std::lock_guard<std::mutex> lock(mutex_);
    if (result != ESP_OK) {
        phase_ = Phase::Idle;
        state_.reset();
        server_.clear();
        ESP_LOGE(kLogTag, "SNTP initialization failed");
        return false;
    }
    phase_ = Phase::Active;
    state_.mark_available();
    return true;
}

Snapshot SntpService::snapshot() const
{
    const EspClock clock;
    return state_.snapshot(clock);
}

void SntpService::sync_callback(timeval* value)
{
    if (!value) return;
    auto& service = instance();
    std::lock_guard<std::mutex> lock(service.mutex_);
    if (service.phase_ == Phase::Idle) return;
    service.state_.mark_synchronized_at(static_cast<uint64_t>(esp_timer_get_time() / 1000));
}
}
