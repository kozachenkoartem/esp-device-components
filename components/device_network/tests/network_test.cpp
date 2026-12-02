#include "device_network/wifi_lifecycle.hpp"
#include "device_network/wifi_event_gate.hpp"
#include "device_network/network_requests.hpp"

#include <cstdlib>

namespace {
using namespace device_network;
void require(bool value) { if (!value) std::abort(); }

class Settings final : public NetworkSettings {
public:
    SettingsResult load_wifi(WifiCredentials* value) override { *value = saved; return load_result; }
    SettingsResult save_wifi(const WifiCredentials& value) override { saved = value; return SettingsResult::Ok; }
    SettingsResult load_ap_password(std::string* value, bool* custom) override
    { *value = "test-password"; *custom = true; return SettingsResult::Ok; }
    SettingsResult save_ap_password(const std::string&) override { return SettingsResult::Ok; }
    SettingsResult load_result = SettingsResult::Ok;
    WifiCredentials saved{"old", "old-password"};
};

class Port final : public NetworkPort {
public:
    bool open_ap(const std::string&) override { ++opens; return true; }
    bool close_ap() override { ++closes; return true; }
    bool connect(const WifiCredentials& value, uint32_t id) override { target = value.ssid; attempt = id; return true; }
    bool disconnect() override { return true; }
    bool enter_ap_only() override { return true; }
    bool leave_ap_only() override { return true; }
    bool ap_restarted_station() const override { return restarted; }
    std::string target;
    uint32_t attempt = 0;
    int opens = 0;
    int closes = 0;
    bool restarted = false;
};
}

int main()
{
    Settings settings;
    Port port;
    WifiLifecycle wifi(settings, port);
    require(wifi.initialize(0) && port.target == "old");
    wifi.got_ip(port.attempt, "10.0.0.2", 1);
    require(wifi.open_recovery(2) == NetworkResult::Ok && port.opens == 1);
    require(wifi.configure_wifi({"new", "bad-password"}, 3) == NetworkResult::Ok);
    wifi.disconnected(port.attempt, 4);
    require(port.target == "old" && settings.saved.ssid == "old" && wifi.status().ap_active);
    require(wifi.status().intentional_reconnect);
    wifi.got_ip(port.attempt, "10.0.0.2", 5);
    require(wifi.status().last_trial == "failed" && !wifi.status().intentional_reconnect);
    require(wifi.enter_maintenance(6) == NetworkResult::Ok && wifi.status().intentional_reconnect);
    wifi.poll(7);
    require(wifi.exit_maintenance(8) == NetworkResult::Ok && wifi.status().intentional_reconnect);
    wifi.got_ip(port.attempt, "10.0.0.2", 9);
    require(!wifi.status().intentional_reconnect);
    wifi.event_loss(10);
    require(!wifi.status().intentional_reconnect);
    wifi.got_ip(port.attempt, "10.0.0.2", 11);
    require(!wifi.status().intentional_reconnect);
    wifi.disconnected(port.attempt, 12);
    require(!wifi.status().intentional_reconnect);

    Settings failed_restore_settings;
    Port failed_restore_port;
    WifiLifecycle failed_restore(failed_restore_settings, failed_restore_port);
    require(failed_restore.initialize(0));
    failed_restore.got_ip(failed_restore_port.attempt, "10.0.0.2", 1);
    require(failed_restore.open_recovery(2) == NetworkResult::Ok);
    require(failed_restore.configure_wifi({"new", "new-password"}, 3) == NetworkResult::Ok);
    failed_restore.disconnected(failed_restore_port.attempt, 4);
    require(failed_restore.status().intentional_reconnect);
    failed_restore.poll(30005);
    require(!failed_restore.status().intentional_reconnect);

    Settings restart_settings;
    Port restart_port;
    WifiLifecycle restarted(restart_settings, restart_port);
    require(restarted.initialize(0));
    restarted.got_ip(restart_port.attempt, "10.0.0.2", 1);
    restart_port.restarted = true;
    require(restarted.open_recovery(2) == NetworkResult::Ok && restarted.status().intentional_reconnect);
    restarted.got_ip(restart_port.attempt, "10.0.0.2", 3);
    require(!restarted.status().intentional_reconnect);

    Settings failed_ap_restart_settings;
    Port failed_ap_restart_port;
    WifiLifecycle failed_ap_restart(failed_ap_restart_settings, failed_ap_restart_port);
    require(failed_ap_restart.initialize(0));
    failed_ap_restart.got_ip(failed_ap_restart_port.attempt, "10.0.0.2", 1);
    failed_ap_restart_port.restarted = true;
    require(failed_ap_restart.open_recovery(2) == NetworkResult::Ok && failed_ap_restart.status().intentional_reconnect);
    failed_ap_restart.poll(30003);
    require(!failed_ap_restart.status().intentional_reconnect);

    Settings corrupt;
    corrupt.load_result = SettingsResult::Corrupt;
    Port untouched;
    WifiLifecycle failed(corrupt, untouched);
    require(!failed.initialize(0) && untouched.opens == 0 && untouched.attempt == 0);

    WifiEventGate events;
    const std::array<uint8_t, 6> ap{1, 2, 3, 4, 5, 6};
    events.begin(7, "new", 10);
    require(events.disconnected(11, "old", ap) == LinkLoss::Boundary);
    events.started(11);
    require(!events.associated(10, "new", ap) && events.associated(12, "new", ap));
    require(events.ip(13, ap) == 7);

    NetworkRequests requests;
    WifiStatus initial;
    initial.state = "ap_ready";
    initial.ap_active = true;
    const auto id = requests.reserve(NetworkOperation::Configure, {"ssid", "password"}, {}, initial);
    require(id && !requests.take(999));
    requests.finish_response(id, false, 0);
    require(!requests.pending() && requests.last_result() == "response_failed");
}
