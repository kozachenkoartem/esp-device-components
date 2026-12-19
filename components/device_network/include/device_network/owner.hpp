#pragma once

#include <atomic>
#include <mutex>
#include <string>

#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "device_network/network_hold.hpp"
#include "device_network/network_observer.hpp"
#include "device_network/network_requests.hpp"
#include "device_network/settings.hpp"
#include "device_network/wifi_event_gate.hpp"
#include "device_network/wifi_lifecycle.hpp"

namespace device_network {
struct NetworkConfig {
    std::string hostname;
    std::string ap_ssid;
    uint8_t max_ap_clients = 4;
    bool disable_power_save = false;
};

enum class WifiPowerSave { None, MinModem, MaxModem };
struct NetworkDiagnostics {
    uint64_t raw_events = 0, queued_events = 0, queue_overflows = 0, discarded_events = 0, processed_events = 0;
    uint64_t raw_disconnects = 0, processed_disconnects = 0, link_losses = 0, other_disconnects = 0;
    uint64_t disconnect_boundaries = 0, ignored_disconnects = 0;
    uint64_t connect_calls = 0, connect_failures = 0, configuration_failures = 0;
    uint64_t initial_connections = 0, reconnections = 0, ip_updates = 0;
    uint64_t reason_4 = 0, reason_200 = 0, reason_2 = 0, reason_8 = 0, reason_other = 0;
    uint64_t last_connected_ms = 0, last_disconnected_ms = 0;
    bool last_connected_known = false, last_disconnect_known = false;
    uint64_t lost_ip_events = 0, lost_ip_query_errors = 0, lost_ip_reconciliations = 0;
    bool lost_ip_reconcile_pending = false;
};
struct NetworkSnapshot {
    WifiStatus status;
    std::string hostname;
    std::string ap_ssid;
    uint64_t ap_remaining_ms = 0;
    uint32_t command_id = 0;
    std::string command_result;
    WifiPowerSave power_save = WifiPowerSave::None;
    bool power_save_known = false;
    bool power_save_error = false;
    NetworkDiagnostics diagnostics;
};

// Один process-lifetime owner управляет Wi-Fi; start и poll вызывает один task.
// Observer и context устанавливаются до start, живут дольше owner и не блокируют его.
class NetworkOwner final : private NetworkPort {
public:
    static constexpr char kApAddress[] = "192.168.4.1";
    NetworkOwner(NetworkSettings& settings, NetworkObserver observer = nullptr, void* observer_context = nullptr)
        : settings_(settings), observer_(observer), observer_context_(observer_context), lifecycle_(settings, *this) {}
    NetworkOwner(const NetworkOwner&) = delete;
    NetworkOwner& operator=(const NetworkOwner&) = delete;
    NetworkOwner(NetworkOwner&&) = delete;
    NetworkOwner& operator=(NetworkOwner&&) = delete;
    esp_err_t start(const NetworkConfig& config);
    void poll();
    NetworkSnapshot snapshot();
    uint32_t begin_hold();
    void end_hold(uint32_t token);
    bool begin_background_work();
    void end_background_work();
    uint32_t reserve(NetworkOperation operation, const WifiCredentials& credentials = {}, const std::string& password = {});
    void finish_response(uint32_t id, bool sent);

private:
    enum class EventType { Associated, Disconnected, Ip, LostIp };
    struct Event {
        EventType type;
        uint32_t sequence;
        uint64_t observed_ms;
        char ssid[33] = {};
        std::array<uint8_t, 6> bssid{};
        char ip[16] = {};
    };
    static void event_handler(void*, esp_event_base_t, int32_t, void*);
    bool open_ap(const std::string& password) override;
    bool close_ap() override;
    bool connect(const WifiCredentials& credentials, uint32_t attempt) override;
    bool disconnect() override;
    bool enter_ap_only() override;
    bool leave_ap_only() override;
    bool station_idle() const override { return station_idle_; }
    bool ap_restarted_station() const override { return radio_restarted_; }
    bool configure_ap(const std::string& password);
    void apply_power_save();
    void service_link(uint64_t now);
    void publish();
    void process_event(const Event& event);
    void service_ip_loss(uint64_t now);

    esp_netif_t* ap_netif_ = nullptr;
    esp_netif_t* sta_netif_ = nullptr;
    NetworkSettings& settings_;
    NetworkObserver observer_;
    void* observer_context_;
    WifiLifecycle lifecycle_;
    WifiEventGate link_;
    QueueHandle_t events_ = nullptr;
    std::atomic<uint32_t> event_sequence_{0};
    std::atomic<bool> event_overflow_{false};
    WifiCredentials target_;
    NetworkConfig config_;
    std::string configured_ap_password_;
    uint64_t disconnect_deadline_ = 0;
    bool radio_restarted_ = false;
    bool radio_running_ = false;
    bool station_idle_ = true;
    bool start_pending_ = false;
    bool start_attempted_ = false;
    uint64_t next_snapshot_ = 0;
    uint32_t maintenance_start_id_ = 0;
    bool network_command_running_ = false;
    NetworkHold hold_;
    uint32_t hold_id_ = 0;
    uint64_t hold_started_ = 0;
    uint64_t paused_ms_ = 0;
    bool background_work_ = false;
    bool power_save_error_ = false;
    bool lost_ip_pending_ = false;
    uint64_t lost_ip_retry_at_ = 0;
    bool connected_once_ = false;
    std::mutex diagnostics_mutex_;
    NetworkDiagnostics diagnostics_;
    std::mutex mutex_;
    NetworkRequests requests_;
    NetworkSnapshot snapshot_;
};
}
