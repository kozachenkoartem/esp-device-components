#include "device_time/sntp.hpp"

#include <sys/time.h>
#include <array>
#include <cstring>
#include "esp_err.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_timer.h"

namespace device_time {
namespace {
constexpr char kLogTag[] = "device_time";
constexpr size_t kMaxServerBytes = 253;
std::array<char, kMaxServerBytes + 1> stable_server{};
esp_err_t copy_server_on_tcpip(void* value)
{
    const auto* server = static_cast<const char*>(value);
    std::memcpy(stable_server.data(), server, std::strlen(server) + 1);
    return ESP_OK;
}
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
    std::unique_lock<std::mutex> operation(operation_mutex_, std::try_to_lock);
    if (!operation.owns_lock()) return false;
    return start_locked(server, false);
}

bool SntpService::reconfigure(const char* server)
{
    if (!server || !*server || std::strlen(server) > kMaxServerBytes) return false;
    std::unique_lock<std::mutex> operation(operation_mutex_, std::try_to_lock);
    if (!operation.owns_lock()) return false;
    bool active;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active = phase_ == Phase::Active;
        phase_ = Phase::Idle;
        attempt_synchronized_ = false;
    }
    if (active) esp_netif_sntp_deinit();
    return start_locked(server, true);
}

bool SntpService::attempt_synchronized() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return attempt_synchronized_;
}

uint64_t SntpService::attempt_age_ms() const
{
    const auto now = static_cast<uint64_t>(esp_timer_get_time() / 1000);
    std::lock_guard<std::mutex> lock(mutex_);
    return now >= attempt_started_ms_ ? now - attempt_started_ms_ : 0;
}

bool SntpService::start_locked(const char* server, bool preserve_time)
{
    if (!server || !*server || std::strlen(server) > kMaxServerBytes) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (phase_ == Phase::Active) return server_ == server;
        if (phase_ == Phase::Starting) return false;
        server_ = server;
        if (!preserve_time) state_.reset();
        attempt_synchronized_ = false;
        attempt_started_ms_ = static_cast<uint64_t>(esp_timer_get_time() / 1000);
        phase_ = Phase::Starting;
    }
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(stable_server.data());
    config.wait_for_sync = false;
    config.sync_cb = sync_callback;
    const auto result = esp_sntp_enabled() ? ESP_ERR_INVALID_STATE :
        esp_netif_tcpip_exec(copy_server_on_tcpip, const_cast<char*>(server_.c_str())) != ESP_OK ? ESP_FAIL :
        esp_netif_sntp_init(&config);
    std::lock_guard<std::mutex> lock(mutex_);
    if (result != ESP_OK) {
        phase_ = Phase::Idle;
        if (!preserve_time) state_.reset();
        else state_.mark_setup_failed();
        attempt_synchronized_ = false;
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
    service.attempt_synchronized_ = true;
    service.state_.mark_synchronized_at(static_cast<uint64_t>(esp_timer_get_time() / 1000));
}
}
