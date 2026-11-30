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
    std::string target;
    uint32_t attempt = 0;
    int opens = 0;
    int closes = 0;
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
    wifi.got_ip(port.attempt, "10.0.0.2", 5);
    require(wifi.status().last_trial == "failed");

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
