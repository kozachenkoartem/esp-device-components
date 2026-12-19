#include "device_network/owner.hpp"

#include <cstring>
#include <algorithm>
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/ip4_addr.h"
#include "freertos/task.h"

namespace device_network {
namespace {
constexpr char kLogTag[] = "device_network";
constexpr uint64_t kDisconnectWaitMs = 2000;
constexpr uint64_t kSnapshotIntervalMs = 200;
constexpr uint64_t kLostIpRetryMs = 1000;
constexpr uint64_t kHoldWaitMs = 2000;
constexpr uint32_t kHoldPollMs = 10;
constexpr size_t kMaxSsidBytes = 32;
constexpr size_t kMaxHostnameBytes = 63;
constexpr uint8_t kMaxApClients = 4;
constexpr unsigned kEventCapacity = 32;
constexpr unsigned kEventBudget = 8;
std::atomic<NetworkOwner*> owner{nullptr};
uint64_t now_ms() { return esp_timer_get_time() / 1000; }
void increment(uint64_t& value) { if (value != UINT64_MAX) ++value; }

bool valid_config(const NetworkConfig& config)
{
    if (config.ap_ssid.empty() || config.ap_ssid.size() > kMaxSsidBytes ||
        config.ap_ssid.find('\0') != std::string::npos || config.hostname.empty() ||
        config.hostname.size() > kMaxHostnameBytes || config.hostname.front() == '-' || config.hostname.back() == '-' ||
        config.max_ap_clients == 0 || config.max_ap_clients > kMaxApClients) return false;
    return std::all_of(config.hostname.begin(), config.hostname.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
    });
}

const char* result_name(NetworkResult result)
{
    switch (result) {
    case NetworkResult::Ok: return "ok";
    case NetworkResult::Busy: return "busy";
    case NetworkResult::Invalid: return "invalid_input";
    case NetworkResult::StorageFailed: return "storage_failed";
    case NetworkResult::DriverFailed: return "driver_failed";
    case NetworkResult::NotReady: return "not_ready";
    }
    return "failed";
}
}

esp_err_t NetworkOwner::start(const NetworkConfig& config)
{
    if (start_attempted_ || !valid_config(config)) return ESP_ERR_INVALID_ARG;
    bool custom = false;
    std::string ap_password;
    if (settings_.load_ap_password(&ap_password, &custom) != SettingsResult::Ok || !valid_ap_password(ap_password)) return ESP_FAIL;
    NetworkOwner* expected = nullptr;
    if (!owner.compare_exchange_strong(expected, this)) return ESP_ERR_INVALID_STATE;
    start_attempted_ = true;
    config_ = config;
    ESP_RETURN_ON_ERROR(esp_netif_init(), kLogTag, "network initialization failed");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), kLogTag, "event loop initialization failed");
    ap_netif_ = esp_netif_create_default_wifi_ap();
    sta_netif_ = esp_netif_create_default_wifi_sta();
    if (!ap_netif_ || !sta_netif_) return ESP_ERR_NO_MEM;
    const auto dhcp_stop = esp_netif_dhcps_stop(ap_netif_);
    if (dhcp_stop != ESP_OK && dhcp_stop != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        ESP_LOGE(kLogTag, "DHCP stop failed: %s", esp_err_to_name(dhcp_stop));
        return dhcp_stop;
    }
    esp_netif_ip_info_t ip = {};
    IP4_ADDR(&ip.ip, 192, 168, 4, 1);
    IP4_ADDR(&ip.gw, 192, 168, 4, 1);
    IP4_ADDR(&ip.netmask, 255, 255, 255, 0);
    ESP_RETURN_ON_ERROR(esp_netif_set_ip_info(ap_netif_, &ip), kLogTag, "AP IP failed");
    ESP_RETURN_ON_ERROR(esp_netif_dhcps_start(ap_netif_), kLogTag, "DHCP start failed");
    events_ = xQueueCreate(kEventCapacity, sizeof(Event));
    if (!events_) return ESP_ERR_NO_MEM;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), kLogTag, "Wi-Fi initialization failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), kLogTag, "Wi-Fi RAM storage failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event_handler, this, nullptr), kLogTag, "Wi-Fi handler failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, event_handler, this, nullptr), kLogTag, "IP handler failed");
    // Готовим защищённый AP до запуска радио: открытая сеть не объявляется даже кратко.
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_APSTA), kLogTag, "initial mode failed");
    if (!configure_ap(ap_password)) return ESP_FAIL;
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), kLogTag, "station mode failed");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), kLogTag, "Wi-Fi start failed");
    apply_power_save();
    radio_running_ = true;
    if (!lifecycle_.initialize(now_ms())) return ESP_FAIL;
    publish();
    return ESP_OK;
}

bool NetworkOwner::configure_ap(const std::string& password)
{
    if (!valid_ap_password(password)) return false;
    wifi_config_t config = {};
    std::memcpy(config.ap.ssid, config_.ap_ssid.data(), config_.ap_ssid.size());
    std::memcpy(config.ap.password, password.data(), password.size());
    config.ap.ssid_len = config_.ap_ssid.size();
    config.ap.max_connection = config_.max_ap_clients;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    if (esp_wifi_set_config(WIFI_IF_AP, &config) != ESP_OK) return false;
    configured_ap_password_ = password;
    return true;
}

void NetworkOwner::apply_power_save()
{
    if (config_.disable_power_save) power_save_error_ = esp_wifi_set_ps(WIFI_PS_NONE) != ESP_OK;
}

bool NetworkOwner::open_ap(const std::string& password)
{
    radio_restarted_ = password != configured_ap_password_;
    if (radio_restarted_) {
        link_.invalidate();
        if (esp_wifi_stop() != ESP_OK) return false;
        radio_running_ = false;
        station_idle_ = true;
        if (esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK || !configure_ap(password) || esp_wifi_start() != ESP_OK) {
            esp_wifi_set_mode(WIFI_MODE_STA);
            radio_running_ = esp_wifi_start() == ESP_OK;
            if (radio_running_) apply_power_save();
            return false;
        }
        radio_running_ = true;
        apply_power_save();
    } else if (esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) return false;
    if (!radio_running_) {
        if (esp_wifi_start() != ESP_OK) return false;
        apply_power_save();
        radio_running_ = true;
        station_idle_ = true;
        radio_restarted_ = true;
    }
    ESP_LOGI(kLogTag, "Protected AP enabled");
    return true;
}

bool NetworkOwner::close_ap()
{
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) return false;
    ESP_LOGI(kLogTag, "AP stopped; station lifecycle continues");
    return true;
}

bool NetworkOwner::connect(const WifiCredentials& credentials, uint32_t attempt)
{
    if (!valid_wifi_credentials(credentials)) return false;
    if (!radio_running_) {
        if (esp_wifi_start() != ESP_OK) return false;
        apply_power_save();
        radio_running_ = true;
        station_idle_ = true;
    }
    target_ = credentials;
    start_pending_ = true;
    link_.begin(attempt, credentials.ssid, event_sequence_.load());
    disconnect_deadline_ = now_ms() + kDisconnectWaitMs;
    const auto result = esp_wifi_disconnect();
    wifi_ap_record_t ap = {};
    if (result == ESP_ERR_WIFI_NOT_CONNECT || (result == ESP_OK && station_idle_ &&
        esp_wifi_sta_get_ap_info(&ap) == ESP_ERR_WIFI_NOT_CONNECT)) {
        station_idle_ = true;
        link_.disconnected_already(event_sequence_.load());
    }
    else if (result != ESP_OK) { link_.invalidate(); return false; }
    return true;
}

bool NetworkOwner::disconnect()
{
    start_pending_ = false;
    link_.begin(link_.attempt(), target_.ssid, event_sequence_.load());
    const auto result = esp_wifi_disconnect();
    if (result == ESP_ERR_WIFI_NOT_CONNECT) { station_idle_ = true; link_.invalidate(); }
    return result == ESP_OK || result == ESP_ERR_WIFI_NOT_CONNECT;
}

bool NetworkOwner::enter_ap_only()
{
    start_pending_ = false;
    link_.invalidate();
    if (esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK) return false;
    wifi_mode_t mode = WIFI_MODE_NULL;
    return esp_wifi_get_mode(&mode) == ESP_OK && mode == WIFI_MODE_AP;
}

bool NetworkOwner::leave_ap_only()
{
    return esp_wifi_set_mode(WIFI_MODE_APSTA) == ESP_OK;
}

void NetworkOwner::service_link(uint64_t now)
{
    if (start_pending_ && link_.disconnecting() && now >= disconnect_deadline_) {
        const auto attempt = link_.attempt();
        link_.invalidate();
        start_pending_ = false;
        // Потерянное событие отключения не оставляет автомат в вечном ожидании.
        if (esp_wifi_stop() == ESP_OK) {
            radio_running_ = false;
            station_idle_ = true;
            radio_running_ = esp_wifi_start() == ESP_OK;
            if (radio_running_) apply_power_save();
        }
        lifecycle_.disconnected(attempt, now);
        return;
    }
    if (!start_pending_ || !link_.ready()) return;
    wifi_config_t config = {};
    std::memcpy(config.sta.ssid, target_.ssid.data(), target_.ssid.size());
    std::memcpy(config.sta.password, target_.password.data(), target_.password.size());
    const auto attempt = link_.attempt();
    // Все ранее поставленные события отделены границей до новой ассоциации.
    link_.started(event_sequence_.load());
    start_pending_ = false;
    station_idle_ = false;
    auto error = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (error != ESP_OK) {
        std::lock_guard<std::mutex> lock(diagnostics_mutex_);
        increment(diagnostics_.configuration_failures);
    } else {
        { std::lock_guard<std::mutex> lock(diagnostics_mutex_); increment(diagnostics_.connect_calls); }
        error = esp_wifi_connect();
        if (error != ESP_OK) { std::lock_guard<std::mutex> lock(diagnostics_mutex_); increment(diagnostics_.connect_failures); }
    }
    if (error != ESP_OK) {
        link_.invalidate();
        lifecycle_.disconnected(attempt, now);
    }
}

NetworkSnapshot NetworkOwner::snapshot()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

uint32_t NetworkOwner::begin_hold()
{
    uint32_t id = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (background_work_ || network_command_running_ || requests_.pending()) return false;
        id = hold_.request();
    }
    if (!id) return false;
    const auto deadline = now_ms() + kHoldWaitMs;
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto result = hold_.result(id);
            const auto now = now_ms();
            if (now >= deadline) {
                if (result == NetworkHold::Result::Granted) paused_ms_ += now - hold_started_;
                hold_.cancel(id);
                return 0;
            }
            if (result == NetworkHold::Result::Granted) { hold_id_ = id; return id; }
            if (result != NetworkHold::Result::Pending) {
                hold_.cancel(id);
                return 0;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(kHoldPollMs));
    }
}

bool NetworkOwner::begin_background_work()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (hold_.busy() || background_work_) return false;
    background_work_ = true;
    return true;
}

void NetworkOwner::end_background_work()
{
    std::lock_guard<std::mutex> lock(mutex_);
    background_work_ = false;
}

void NetworkOwner::end_hold(uint32_t token)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!token || token != hold_id_) return;
    if (hold_.granted()) paused_ms_ += now_ms() - hold_started_;
    hold_.release(hold_id_);
    hold_id_ = 0;
}

uint32_t NetworkOwner::reserve(NetworkOperation operation, const WifiCredentials& credentials, const std::string& password)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (hold_.busy() || network_command_running_) return 0;
    return requests_.reserve(operation, credentials, password, snapshot_.status);
}

void NetworkOwner::finish_response(uint32_t id, bool sent)
{
    std::lock_guard<std::mutex> lock(mutex_);
    requests_.finish_response(id, sent, now_ms());
}

void NetworkOwner::publish()
{
    const auto& status = lifecycle_.status();
    const uint64_t now = now_ms();
    const NetworkNotification notification{status.indication, status.ap_active};
    wifi_ps_type_t actual_ps;
    const bool ps_known = esp_wifi_get_ps(&actual_ps) == ESP_OK &&
        (actual_ps == WIFI_PS_NONE || actual_ps == WIFI_PS_MIN_MODEM || actual_ps == WIFI_PS_MAX_MODEM);
    NetworkDiagnostics diagnostics;
    { std::lock_guard<std::mutex> lock(diagnostics_mutex_); diagnostics=diagnostics_; }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.status = status;
        snapshot_.hostname = config_.hostname;
        snapshot_.ap_ssid = config_.ap_ssid;
        snapshot_.ap_remaining_ms = status.ap_deadline_ms > now ? status.ap_deadline_ms - now : 0;
        snapshot_.command_id = requests_.last_id();
        snapshot_.command_result = requests_.last_result();
        snapshot_.power_save_known = ps_known;
        snapshot_.power_save_error = power_save_error_;
        snapshot_.diagnostics = diagnostics;
        if (ps_known) snapshot_.power_save = actual_ps == WIFI_PS_NONE ? WifiPowerSave::None :
            actual_ps == WIFI_PS_MIN_MODEM ? WifiPowerSave::MinModem : WifiPowerSave::MaxModem;
    }
    if (observer_) observer_(observer_context_, notification);
}

void NetworkOwner::process_event(const Event& event)
{
    { std::lock_guard<std::mutex> lock(diagnostics_mutex_); increment(diagnostics_.processed_events); }
    if (event.type == EventType::Associated) link_.associated(event.sequence, event.ssid, event.bssid);
    else if (event.type == EventType::Disconnected) {
        const auto attempt = link_.attempt();
        const auto loss = link_.disconnected(event.sequence, event.ssid, event.bssid);
        {
            std::lock_guard<std::mutex> lock(diagnostics_mutex_);
            increment(diagnostics_.processed_disconnects);
            if (loss == LinkLoss::Connection) increment(diagnostics_.link_losses);
            else {
                increment(diagnostics_.other_disconnects);
                if (loss == LinkLoss::Boundary) increment(diagnostics_.disconnect_boundaries);
                else increment(diagnostics_.ignored_disconnects);
            }
        }
        if (loss != LinkLoss::Ignore) station_idle_ = true;
        if (loss == LinkLoss::Boundary && !start_pending_) link_.invalidate();
        if (loss == LinkLoss::Connection)
            lifecycle_.disconnected(attempt, now_ms());
    } else if (event.type == EventType::LostIp) {
        lost_ip_pending_ = true;
        lost_ip_retry_at_ = 0;
        std::lock_guard<std::mutex> lock(diagnostics_mutex_);
        increment(diagnostics_.lost_ip_events);
        diagnostics_.lost_ip_reconcile_pending = true;
    } else {
        wifi_ap_record_t ap = {};
        if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return;
        std::array<uint8_t,6> bssid{};
        std::memcpy(bssid.data(), ap.bssid, bssid.size());
        const auto attempt = link_.ip(event.sequence, bssid);
        if (attempt && !event_overflow_.load()) {
            const bool was_connected = lifecycle_.status().connected;
            lifecycle_.got_ip(attempt, event.ip, now_ms());
            if (lifecycle_.status().connected && lifecycle_.status().sta_ip == event.ip) {
                std::lock_guard<std::mutex> lock(diagnostics_mutex_);
                if (was_connected) increment(diagnostics_.ip_updates);
                else {
                    if (connected_once_) increment(diagnostics_.reconnections);
                    else increment(diagnostics_.initial_connections);
                    connected_once_ = true;
                    diagnostics_.last_connected_ms = event.observed_ms;
                    diagnostics_.last_connected_known = true;
                }
            }
            ESP_LOGI(kLogTag, "Station result: %s", lifecycle_.status().message.c_str());
        }
    }
}

void NetworkOwner::service_ip_loss(uint64_t now)
{
    if (!lost_ip_pending_ || now < lost_ip_retry_at_ || event_overflow_.load() || uxQueueMessagesWaiting(events_)) return;
    const auto event_boundary = event_sequence_.load();
    esp_netif_ip_info_t info{};
    if (esp_netif_get_ip_info(sta_netif_,&info) != ESP_OK) {
        lost_ip_retry_at_ = now + kLostIpRetryMs;
        std::lock_guard<std::mutex> lock(diagnostics_mutex_); increment(diagnostics_.lost_ip_query_errors);
        return;
    }
    if (event_sequence_.load() != event_boundary || event_overflow_.load() || uxQueueMessagesWaiting(events_)) return;
    lost_ip_pending_ = false;
    {
        std::lock_guard<std::mutex> lock(diagnostics_mutex_);
        diagnostics_.lost_ip_reconcile_pending = false;
    }
    if (!info.ip.addr && lifecycle_.status().connected && !start_pending_ && lifecycle_.station_transition_complete()) {
        { std::lock_guard<std::mutex> lock(diagnostics_mutex_); increment(diagnostics_.lost_ip_reconciliations); }
        lifecycle_.event_loss(now);
    }
}

void NetworkOwner::poll()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (paused_ms_) { lifecycle_.extend_ap_deadline(paused_ms_); paused_ms_ = 0; }
        const auto& status = lifecycle_.status();
        const bool was_granted = hold_.granted();
        NetworkHold::Conditions conditions;
        conditions.radio_stopped = !radio_running_;
        conditions.station_transition = start_pending_ || !lifecycle_.station_transition_complete();
        conditions.station_disconnecting = !status.connected && !station_idle_;
        conditions.events_pending = event_overflow_.load() || uxQueueMessagesWaiting(events_) != 0;
        conditions.trial = status.trial;
        conditions.ap_closing = status.ap_closing;
        conditions.maintenance_entering = status.maintenance_entering;
        conditions.command_pending = network_command_running_ || requests_.pending();
        conditions.reconciliation = background_work_ || lost_ip_pending_;
        hold_.owner_decide(conditions);
        if (!was_granted && hold_.granted()) hold_started_ = now_ms();
        if (hold_.granted()) return;
    }
    if (event_overflow_.exchange(false)) {
        Event dropped;
        for (unsigned count=0; count<kEventCapacity && xQueueReceive(events_, &dropped, 0) == pdTRUE; ++count) {
            std::lock_guard<std::mutex> lock(diagnostics_mutex_); increment(diagnostics_.discarded_events);
        }
        link_.invalidate();
        lifecycle_.event_loss(now_ms());
    }
    Event event;
    for (unsigned budget = 0; budget < kEventBudget && xQueueReceive(events_, &event, 0) == pdTRUE; ++budget) {
        if (event_overflow_.load()) {
            std::lock_guard<std::mutex> lock(diagnostics_mutex_); increment(diagnostics_.discarded_events); break;
        }
        process_event(event);
    }
    service_ip_loss(now_ms());
    service_link(now_ms());
    lifecycle_.poll(now_ms());
    if (maintenance_start_id_ && !lifecycle_.status().maintenance_entering) {
        std::lock_guard<std::mutex> lock(mutex_);
        requests_.completed(maintenance_start_id_, lifecycle_.status().maintenance ? "ok" : "driver_failed");
        maintenance_start_id_ = 0;
    }
    NetworkRequest command;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto ready = requests_.take(now_ms());
        if (ready) { command = *ready; network_command_running_ = true; }
    }
    if (command.id) {
        NetworkResult result = NetworkResult::Invalid;
        switch (command.operation) {
        case NetworkOperation::Recovery: result = lifecycle_.open_recovery(now_ms()); break;
        case NetworkOperation::Configure: result = lifecycle_.configure_wifi({command.ssid, command.password}, now_ms()); break;
        case NetworkOperation::ApPassword: result = lifecycle_.set_ap_password(command.password); break;
        case NetworkOperation::Acknowledge: result = lifecycle_.acknowledge(now_ms()); break;
        case NetworkOperation::MaintenanceStart: result = lifecycle_.enter_maintenance(now_ms()); break;
        case NetworkOperation::MaintenanceStop: result = lifecycle_.exit_maintenance(now_ms()); break;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        network_command_running_ = false;
        if (command.operation == NetworkOperation::MaintenanceStart && result == NetworkResult::Ok) {
            maintenance_start_id_ = command.id;
            requests_.completed(command.id, "quiescing");
        } else requests_.completed(command.id, result_name(result));
        ESP_LOGI(kLogTag, "Audit: network command %lu result %s", static_cast<unsigned long>(command.id), result_name(result));
    }
    if (command.id || now_ms() >= next_snapshot_) { publish(); next_snapshot_ = now_ms() + kSnapshotIntervalMs; }
}

void NetworkOwner::event_handler(void* context, esp_event_base_t base, int32_t id, void* data)
{
    auto* owner = static_cast<NetworkOwner*>(context);
    Event event{};
    unsigned disconnect_reason = 0;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        event.type = EventType::Associated;
        const auto* connected = static_cast<const wifi_event_sta_connected_t*>(data);
        std::memcpy(event.ssid, connected->ssid, std::min<size_t>(connected->ssid_len, 32));
        std::memcpy(event.bssid.data(), connected->bssid, event.bssid.size());
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        event.type = EventType::Disconnected;
        const auto* disconnected = static_cast<const wifi_event_sta_disconnected_t*>(data);
        disconnect_reason = disconnected->reason;
        std::memcpy(event.ssid, disconnected->ssid, std::min<size_t>(disconnected->ssid_len, 32));
        std::memcpy(event.bssid.data(), disconnected->bssid, event.bssid.size());
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        event.type = EventType::Ip;
        esp_ip4addr_ntoa(&static_cast<const ip_event_got_ip_t*>(data)->ip_info.ip, event.ip, sizeof(event.ip));
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        event.type = EventType::LostIp;
    } else return;
    event.observed_ms = now_ms();
    {
        std::lock_guard<std::mutex> lock(owner->diagnostics_mutex_);
        increment(owner->diagnostics_.raw_events);
        if (event.type == EventType::Disconnected) {
            increment(owner->diagnostics_.raw_disconnects);
            owner->diagnostics_.last_disconnected_ms = event.observed_ms;
            owner->diagnostics_.last_disconnect_known = true;
            auto& counters = owner->diagnostics_;
            if (disconnect_reason == WIFI_REASON_DISASSOC_DUE_TO_INACTIVITY) increment(counters.reason_4);
            else if (disconnect_reason == WIFI_REASON_BEACON_TIMEOUT) increment(counters.reason_200);
            else if (disconnect_reason == WIFI_REASON_AUTH_EXPIRE) increment(counters.reason_2);
            else if (disconnect_reason == WIFI_REASON_ASSOC_LEAVE) increment(counters.reason_8);
            else increment(counters.reason_other);
        }
    }
    event.sequence = owner->event_sequence_.fetch_add(1) + 1;
    if (xQueueSend(owner->events_, &event, 0) != pdTRUE) {
        { std::lock_guard<std::mutex> lock(owner->diagnostics_mutex_); increment(owner->diagnostics_.queue_overflows); }
        owner->event_overflow_.store(true);
    } else {
        std::lock_guard<std::mutex> lock(owner->diagnostics_mutex_); increment(owner->diagnostics_.queued_events);
    }
}
}
