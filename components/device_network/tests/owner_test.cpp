#include "device_network/owner.hpp"
#include "fake_network.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

namespace {
using namespace device_network;
void require(bool value, const char* message)
{
    if (!value) { std::cerr << message << '\n'; std::abort(); }
}

class Settings final : public NetworkSettings {
public:
    SettingsResult load_wifi(WifiCredentials* value) override { *value = saved; return wifi_result; }
    SettingsResult save_wifi(const WifiCredentials& value) override { saved = value; return SettingsResult::Ok; }
    SettingsResult load_ap_password(std::string* value, bool* custom) override
    { *value = ap_password; *custom = true; return SettingsResult::Ok; }
    SettingsResult save_ap_password(const std::string& value) override { ap_password = value; return SettingsResult::Ok; }
    SettingsResult wifi_result = SettingsResult::NotFound;
    WifiCredentials saved{"old", "old-password"};
    std::string ap_password = "test-password";
};

struct ObserverContext { NetworkOwner* owner = nullptr; unsigned calls = 0; };
void observe(void* opaque, const NetworkNotification& notification)
{
    auto& context = *static_cast<ObserverContext*>(opaque);
    const auto snapshot = context.owner->snapshot();
    require(snapshot.status.indication == notification.indication && snapshot.status.ap_active == notification.ap_active,
            "observer sees the committed status without deadlock");
    ++context.calls;
}

struct BlockingObserver {
    std::mutex mutex;
    std::condition_variable ready;
    bool entered = false;
    bool release = false;
};
void block_observer(void* opaque, const NetworkNotification&)
{
    auto& context = *static_cast<BlockingObserver*>(opaque);
    std::unique_lock<std::mutex> lock(context.mutex);
    context.entered = true;
    context.ready.notify_one();
    context.ready.wait(lock, [&] { return context.release; });
}

uint32_t take_hold(NetworkOwner& owner)
{
    uint32_t token = 0;
    std::thread requester([&] { token = owner.begin_hold(); });
    fake_network::wait_for_delay();
    owner.poll();
    requester.join();
    require(token != 0, "owner grants hold");
    return token;
}

void check_startup()
{
    static Settings settings;
    static ObserverContext context;
    static NetworkOwner owner(settings, observe, &context);
    context.owner = &owner;
    require(owner.start({"bad hostname", "TestAP"}) == ESP_ERR_INVALID_ARG, "invalid hostname rejected");
    require(owner.start({"valid", std::string(33, 'a')}) == ESP_ERR_INVALID_ARG, "long SSID rejected");
    require(fake_network::calls.empty(), "invalid config does not touch the radio");
    settings.ap_password = "bad";
    require(owner.start({"device-0001", "TestAP"}) == ESP_FAIL, "invalid AP password rejected");
    require(fake_network::calls.empty(), "invalid AP password does not touch the radio");
    settings.ap_password = "test-password";
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "network starts");
    require(context.calls == 1 && owner.snapshot().status.ap_active, "initial AP status delivered");
    require(std::find(fake_network::calls.begin(), fake_network::calls.end(), "set_ps:none") == fake_network::calls.end(),
            "default configuration preserves SDK power save");
    const auto ap = std::find(fake_network::calls.begin(), fake_network::calls.end(), "set_ap_config");
    const auto start = std::find(fake_network::calls.begin(), fake_network::calls.end(), "wifi_start");
    require(ap != fake_network::calls.end() && start != fake_network::calls.end() && ap < start,
            "protected AP configured before radio start");
    fake_network::now_us = 250000;
    owner.poll();
    require(context.calls >= 2, "periodic notification remains active");
    require(owner.start({"device-0001", "TestAP"}) != ESP_OK, "same owner cannot restart");
    static NetworkOwner second(settings);
    require(second.start({"device-0002", "Test2"}) != ESP_OK, "second owner rejected");
}

void check_power_save(bool fail)
{
    static Settings settings;
    static NetworkOwner owner(settings);
    if (fail) fake_network::fail_operation="set_ps";
    require(owner.start({"device-0001","TestAP",4,true}) == ESP_OK, "power save failure does not block startup");
    auto snapshot=owner.snapshot();
    require(std::find(fake_network::calls.begin(),fake_network::calls.end(),"set_ps:none") != fake_network::calls.end(),
            "meter opts out of power save");
    require(snapshot.power_save_known && snapshot.power_save_error == fail, "power save status and failure visible");
    require(snapshot.power_save == (fail ? WifiPowerSave::MinModem : WifiPowerSave::None), "actual mode reported");
}

void check_power_save_unknown()
{
    static Settings settings;
    static NetworkOwner owner(settings);
    fake_network::fail_operation="get_ps";
    require(owner.start({"device-0001","TestAP"}) == ESP_OK && !owner.snapshot().power_save_known,
            "failed power save query is reported as unknown");
}

void check_event_metrics()
{
    static Settings settings;
    settings.wifi_result = SettingsResult::Ok;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001","TestAP"}) == ESP_OK, "network starts");
    owner.poll();
    const std::array<uint8_t,6> mac{1,2,3,4,5,6};
    fake_network::connected("old",mac);
    fake_network::got_ip(0x0a000002);
    fake_network::now_us=250000;
    owner.poll();
    auto first=owner.snapshot().diagnostics;
    require(first.connect_calls==1 && first.initial_connections==1 && first.reconnections==0, "initial connection counted once");
    fake_network::got_ip(0x0a000002);
    fake_network::now_us=500000;
    owner.poll();
    auto repeat=owner.snapshot().diagnostics;
    require(repeat.initial_connections==1 && repeat.reconnections==0 && repeat.ip_updates==1 &&
            repeat.last_connected_ms==first.last_connected_ms, "duplicate GOT_IP does not imply reconnect");
    fake_network::disconnected("old",mac);
    fake_network::now_us=750000;
    owner.poll();
    auto disconnected=owner.snapshot().diagnostics;
    require(disconnected.raw_disconnects==1 && disconnected.processed_disconnects==1 && disconnected.last_disconnect_known,
            "disconnect callback and owner counters are separate");
    require(disconnected.reason_4==1 && disconnected.reason_200==0, "disconnect reason counters reflect observed event");
    fake_network::disconnected("old",mac);fake_network::now_us=1250000;owner.poll();
    const auto duplicate=owner.snapshot().diagnostics;
    require(duplicate.link_losses==1 && duplicate.ignored_disconnects==1 && duplicate.disconnect_boundaries==0,
            "ignored duplicate is not attributed as a second link loss");
}

void check_lost_ip_reconcile()
{
    static Settings settings;
    settings.wifi_result = SettingsResult::Ok;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001","TestAP"}) == ESP_OK, "network starts");
    owner.poll();
    const std::array<uint8_t,6> mac{1,2,3,4,5,6};
    fake_network::connected("old",mac);fake_network::got_ip(0x0a000002);
    fake_network::now_us=250000;owner.poll();
    const auto calls=std::count(fake_network::calls.begin(),fake_network::calls.end(),"wifi_connect");
    fake_network::lost_ip(false);
    fake_network::now_us=500000;owner.poll();
    require(owner.snapshot().status.connected && std::count(fake_network::calls.begin(),fake_network::calls.end(),"wifi_connect")==calls,
            "stale lost IP with valid current address does not reconnect");
    fake_network::lost_ip(true);fake_network::got_ip(0x0a000002);
    fake_network::now_us=700000;owner.poll();
    require(owner.snapshot().status.connected && std::count(fake_network::calls.begin(),fake_network::calls.end(),"wifi_connect")==calls,
            "queued new IP wins over delayed lost IP");
    fake_network::lost_ip(true);fake_network::inject_ip_during_query=true;
    fake_network::now_us=950000;owner.poll();
    require(owner.snapshot().status.connected && owner.snapshot().diagnostics.lost_ip_reconcile_pending,
            "new IP arriving during netif query defers reconciliation");
    fake_network::now_us=1200000;owner.poll();
    require(owner.snapshot().status.connected && !owner.snapshot().diagnostics.lost_ip_reconcile_pending,
            "new IP is processed before deferred reconciliation");
    fake_network::fail_operation="get_ip";fake_network::lost_ip(true);
    fake_network::now_us=1450000;owner.poll();
    require(owner.snapshot().diagnostics.lost_ip_reconcile_pending && owner.snapshot().status.connected,
            "failed netif query is unknown, not forced reconnect");
    fake_network::fail_operation.clear();fake_network::now_us=2700000;owner.poll();
    require(!owner.snapshot().diagnostics.lost_ip_reconcile_pending && !owner.snapshot().status.connected,
            "actual IP loss is reconciled on later successful query");
}

void check_hold_and_overflow()
{
    static Settings settings;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "network starts without observer");
    uint32_t token = 0;
    std::thread requester([&] { token = owner.begin_hold(); });
    fake_network::wait_for_delay();
    require(!owner.reserve(NetworkOperation::Configure, {"new", "password"}), "pending hold blocks commands");
    require(!owner.begin_background_work(), "pending hold blocks background work");
    owner.poll();
    requester.join();
    require(token != 0, "pending hold granted");
    owner.end_hold(token + 1);
    require(!owner.reserve(NetworkOperation::Configure, {"new", "password"}), "stale release does not unlock");
    const std::array<uint8_t, 6> mac{1, 2, 3, 4, 5, 6};
    for (unsigned i = 0; i < 40; ++i) fake_network::disconnected("old", mac);
    owner.poll();
    require(owner.snapshot().status.state == "ap_ready", "granted hold defers queued events");
    owner.end_hold(token);
    fake_network::now_us = 250000;
    owner.poll();
    require(owner.snapshot().status.state == "failed", "event overflow is handled after release");
    const auto diagnostics=owner.snapshot().diagnostics;
    require(diagnostics.raw_disconnects==40 && diagnostics.raw_events==diagnostics.queued_events+diagnostics.queue_overflows &&
            diagnostics.queued_events==diagnostics.processed_events+diagnostics.discarded_events,
            "raw, queued, overflow and discarded event counts remain distinct");
    require(owner.begin_background_work(), "background work resumes after hold");
    require(!owner.begin_hold(), "background work excludes hold acquisition");
    owner.end_background_work();
    const auto request = owner.reserve(NetworkOperation::Configure, {"new", "password"});
    require(request != 0, "commands resume after release");
    owner.finish_response(request, false);
    fake_network::now_us += 250000;
    owner.poll();
    require(owner.snapshot().command_result == "response_failed", "failed response does not activate command");
}

void check_hold_timeout()
{
    static Settings settings;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "network starts");
    uint32_t token = 99;
    std::thread requester([&] { token = owner.begin_hold(); });
    fake_network::wait_for_delay();
    fake_network::now_us = 2100000;
    requester.join();
    require(token == 0, "unanswered hold times out");
    owner.poll();
    require(owner.reserve(NetworkOperation::Configure, {"new", "password"}) != 0,
            "late owner poll cannot grant an orphaned hold");
}

void check_late_grant()
{
    static Settings settings;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "network starts");
    fake_network::block_delays();
    uint32_t token = 99;
    std::thread requester([&] { token = owner.begin_hold(); });
    fake_network::wait_for_delay();
    fake_network::now_us = 2100000;
    owner.poll();
    fake_network::release_delays();
    requester.join();
    require(token == 0, "late owner grant cannot bypass acquisition deadline");
    owner.poll();
    require(owner.reserve(NetworkOperation::Configure, {"new", "password"}) != 0,
            "expired granted hold is released without an orphan");
}

void check_invalid_saved_credentials()
{
    static Settings settings;
    settings.wifi_result = SettingsResult::Ok;
    settings.saved = {std::string(256, 'a'), "password"};
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_FAIL, "invalid saved SSID rejected");
    require(std::find(fake_network::calls.begin(), fake_network::calls.end(), "set_sta_config") == fake_network::calls.end(),
            "oversized credentials never reach ESP fixed-size buffer");
}

void check_partial_start_failure(const std::string& failure)
{
    static Settings settings;
    static NetworkOwner owner(settings);
    fake_network::fail_operation = failure;
    require(owner.start({"device-0001", "TestAP"}) != ESP_OK, "partial start failure is reported");
    fake_network::fail_operation.clear();
    require(owner.start({"device-0001", "TestAP"}) != ESP_OK, "partially initialized owner cannot restart");
    static NetworkOwner second(settings);
    require(second.start({"device-0002", "Test2"}) != ESP_OK, "partial initialization retains exclusive owner");
    if (failure == "register_ip" || failure == "wifi_start") {
        fake_network::disconnected("old", {1, 2, 3, 4, 5, 6});
        require(fake_network::queued_events() == 1, "registered callback retains valid queue after start failure");
    }
    if (failure == "dhcp_start" || failure == "event_loop" || failure == "queue_create")
        require(std::find(fake_network::calls.begin(), fake_network::calls.end(), "wifi_start") == fake_network::calls.end(),
                "early failure does not start the radio");
}

void check_saved_connection_driver_retry()
{
    static Settings settings;
    settings.wifi_result = SettingsResult::Ok;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "saved network owner starts");
    fake_network::fail_operation = "wifi_connect";
    owner.poll();
    require(owner.snapshot().status.state == "reconnecting" && !owner.snapshot().status.connected,
            "driver connect failure remains recoverable");
    fake_network::fail_operation.clear();
    fake_network::now_us = 5001000;
    owner.poll();
    owner.poll();
    require(std::count(fake_network::calls.begin(), fake_network::calls.end(), "wifi_connect") == 2,
            "saved station is retried after driver failure");
}

void check_ap_deadline_pause()
{
    static Settings settings;
    settings.wifi_result = SettingsResult::Ok;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "saved network starts");
    owner.poll();
    const std::array<uint8_t, 6> mac{1, 2, 3, 4, 5, 6};
    fake_network::connected("old", mac);
    fake_network::got_ip(0x0a000002);
    fake_network::now_us = 201000;
    owner.poll();
    require(owner.snapshot().status.connected, "saved network receives IP");
    const auto request = owner.reserve(NetworkOperation::Recovery);
    require(request != 0, "recovery accepted");
    owner.finish_response(request, true);
    fake_network::now_us = 702000;
    owner.poll();
    auto snapshot = owner.snapshot();
    require(snapshot.status.ap_active && snapshot.status.recovery, "recovery AP is active");
    const auto deadline = snapshot.status.ap_deadline_ms;
    fake_network::now_us = static_cast<int64_t>(deadline - 1000) * 1000;
    owner.poll();
    const auto token = take_hold(owner);
    fake_network::now_us += 5000000;
    owner.poll();
    require(owner.snapshot().status.ap_active, "AP remains active past original deadline during hold");
    owner.end_hold(token);
    owner.poll();
    require(owner.snapshot().status.ap_active, "remaining AP lifetime resumes after hold");
    fake_network::now_us += 1001000;
    owner.poll();
    require(!owner.snapshot().status.ap_active, "AP closes after remaining lifetime");
}

void check_event_after_hold_inspection()
{
    static Settings settings;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "network starts");
    uint32_t token = 0;
    std::thread requester([&] { token = owner.begin_hold(); });
    fake_network::wait_for_delay();
    fake_network::inject_after_queue_check = true;
    owner.poll();
    requester.join();
    require(token && fake_network::queued_events() == 1, "event arriving at hold boundary stays queued");
    owner.poll();
    require(fake_network::queued_events() == 1, "queued event is deferred throughout hold");
    owner.end_hold(token);
    owner.poll();
    require(fake_network::queued_events() == 0, "queued event is processed after release");
}

void check_same_ssid_stale_disconnect()
{
    static Settings settings;
    settings.wifi_result = SettingsResult::Ok;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP"}) == ESP_OK, "saved network starts");
    owner.poll();
    const std::array<uint8_t, 6> old_mac{1, 2, 3, 4, 5, 6};
    const std::array<uint8_t, 6> new_mac{6, 5, 4, 3, 2, 1};
    fake_network::connected("old", old_mac);
    fake_network::got_ip(0x0a000002);
    fake_network::now_us = 201000;
    owner.poll();
    const auto recovery = owner.reserve(NetworkOperation::Recovery);
    require(recovery != 0, "recovery is reserved");
    owner.finish_response(recovery, true);
    fake_network::now_us = 702000;
    owner.poll();
    const auto trial = owner.reserve(NetworkOperation::Configure, {"old", "new-password"});
    require(trial != 0, "same-SSID trial is reserved");
    owner.finish_response(trial, true);
    fake_network::now_us = 1203000;
    owner.poll();
    fake_network::disconnected("old", old_mac);
    fake_network::now_us = 1204000;
    owner.poll();
    fake_network::connected("old", new_mac);
    fake_network::disconnected("old", old_mac);
    fake_network::station_connected = true;
    fake_network::got_ip(0x0a000003);
    fake_network::now_us = 1450000;
    owner.poll();
    require(owner.snapshot().status.last_trial == "success" && settings.saved.password == "new-password",
            "delayed disconnect from old BSSID cannot reject a valid new association");
}

void check_blocking_observer_snapshot()
{
    static Settings settings;
    static BlockingObserver context;
    static NetworkOwner owner(settings, block_observer, &context);
    bool started = false;
    std::thread starter([&] { started = owner.start({"device-0001", "TestAP"}) == ESP_OK; });
    {
        std::unique_lock<std::mutex> lock(context.mutex);
        context.ready.wait(lock, [&] { return context.entered; });
    }
    require(owner.snapshot().status.ap_active, "published snapshot remains readable while observer runs");
    {
        std::lock_guard<std::mutex> lock(context.mutex);
        context.release = true;
    }
    context.ready.notify_one();
    starter.join();
    require(started, "owner starts after observer returns");
}

void check_ap_password_radio_restart(bool power_save = false)
{
    static Settings settings;
    settings.wifi_result = SettingsResult::Ok;
    static NetworkOwner owner(settings);
    require(owner.start({"device-0001", "TestAP",4,power_save}) == ESP_OK, "saved network starts");
    owner.poll();
    const std::array<uint8_t, 6> mac{1, 2, 3, 4, 5, 6};
    fake_network::connected("old", mac);
    fake_network::got_ip(0x0a000002);
    fake_network::now_us = 201000;
    owner.poll();
    const auto password = owner.reserve(NetworkOperation::ApPassword, {}, "new-ap-password");
    require(password != 0, "AP password change reserved");
    owner.finish_response(password, true);
    fake_network::now_us = 702000;
    owner.poll();
    const auto recovery = owner.reserve(NetworkOperation::Recovery);
    require(recovery != 0, "recovery reserved after password change");
    owner.finish_response(recovery, true);
    fake_network::now_us = 1203000;
    owner.poll();
    require(owner.snapshot().status.ap_active && settings.ap_password == "new-ap-password" &&
            std::count(fake_network::calls.begin(), fake_network::calls.end(), "wifi_stop") == 1 &&
            std::count(fake_network::calls.begin(), fake_network::calls.end(), "wifi_start") == 2,
            "new AP password is applied through one radio restart");
    require(settings.saved.ssid == "old" && settings.saved.password == "old-password",
            "AP password update keeps saved station credentials");
    if (power_save) require(std::count(fake_network::calls.begin(),fake_network::calls.end(),"set_ps:none")==2 &&
                            owner.snapshot().power_save == WifiPowerSave::None, "power save setting reapplied after radio restart");
}
}

int main(int argc, char** argv)
{
    require(argc == 2, "test case required");
    const std::string mode = argv[1];
    if (mode == "startup") check_startup();
    else if (mode == "hold") check_hold_and_overflow();
    else if (mode == "timeout") check_hold_timeout();
    else if (mode == "late_grant") check_late_grant();
    else if (mode == "invalid_saved") check_invalid_saved_credentials();
    else if (mode == "deadline") check_ap_deadline_pause();
    else if (mode == "hold_event") check_event_after_hold_inspection();
    else if (mode == "stale_bssid") check_same_ssid_stale_disconnect();
    else if (mode == "observer") check_blocking_observer_snapshot();
    else if (mode == "ap_password") check_ap_password_radio_restart();
    else if (mode == "power_save_restart") check_ap_password_radio_restart(true);
    else if (mode == "power_save") check_power_save(false);
    else if (mode == "power_save_error") check_power_save(true);
    else if (mode == "power_save_unknown") check_power_save_unknown();
    else if (mode == "event_metrics") check_event_metrics();
    else if (mode == "lost_ip") check_lost_ip_reconcile();
    else if (mode == "retry_connect") check_saved_connection_driver_retry();
    else if (mode == "register_ip" || mode == "wifi_start" || mode == "dhcp_start" ||
             mode == "event_loop" || mode == "queue_create") check_partial_start_failure(mode);
    else std::abort();
}
