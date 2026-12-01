#include "device_network/persistent_settings.hpp"

#include <cstdlib>
#include <map>

namespace {
void require(bool ok) { if (!ok) std::abort(); }
using namespace device_storage;
struct Memory final : KeyValueStore {
    Result get(const std::string& key, std::vector<uint8_t>* out) const override {
        const auto item = values.find(key);
        if (item == values.end()) return Result::NotFound;
        *out = item->second; return Result::Ok;
    }
    Result put(const std::string& key, const std::vector<uint8_t>& value) override {
        const bool fail = ++mutations == fail_at;
        if (!fail || visible_on_failure) values[key] = value;
        if (!fail || persist) durable[key] = value;
        return fail ? Result::Failed : Result::Ok;
    }
    Result erase(const std::string& key) override {
        const bool fail = ++mutations == fail_at;
        const bool found = values.count(key) != 0;
        if (!fail || visible_on_failure) values.erase(key);
        if (!fail || persist) durable.erase(key);
        return fail ? Result::Failed : found ? Result::Ok : Result::NotFound;
    }
    void reboot() { values = durable; fail_at = 0; }
    std::map<std::string, std::vector<uint8_t>> values;
    std::map<std::string, std::vector<uint8_t>> durable;
    int mutations = 0, fail_at = 0;
    bool persist = false, visible_on_failure = true;
};
}

int main()
{
    using namespace device_network;
    const PersistentSettingsConfig config{"wifi", "wifi_rollback", "ap_password", "initial-ap-password"};
    const WifiCredentials old{"old-network", "old-password"}, replacement{"new-network", "new-password"};
    for (int step = 1; step <= 3; ++step) {
        for (const bool survives : {false, true}) {
          for (const bool visible : {false, true}) {
            Memory storage;
            StorageFaultLatch first_boot;
            PersistentSettings first(storage, first_boot, config);
            require(first.save_wifi(old) == SettingsResult::Ok);
            storage.fail_at = storage.mutations + step;
            storage.persist = survives;
            storage.visible_on_failure = visible;
            require(first.save_wifi(replacement) == SettingsResult::Failed);
            WifiCredentials result;
            require(first.load_wifi(&result) == SettingsResult::Failed);
            require(first.save_wifi(old) == SettingsResult::Failed);
            storage.reboot();
            StorageFaultLatch reboot;
            PersistentSettings recovered(storage, reboot, config);
            require(recovered.load_wifi(&result) == SettingsResult::Ok);
            const auto& expected = step == 3 && survives ? replacement : old;
            require(result.ssid == expected.ssid && result.password == expected.password);
          }
        }
    }
    Memory legacy_storage;
    StorageFaultLatch legacy_latch;
    PersistentSettings legacy(legacy_storage, legacy_latch, config, DurabilityPolicy::LegacyReadback);
    legacy_storage.fail_at = 1;
    legacy_storage.persist = true;
    require(legacy.save_wifi(old) == SettingsResult::Ok);
    require(legacy_storage.values.at("wifi") == std::vector<uint8_t>({11, 12, 'o','l','d','-','n','e','t','w','o','r','k',
                                                                      'o','l','d','-','p','a','s','s','w','o','r','d'}));
    std::string password;
    bool custom = true;
    require(legacy.load_ap_password(&password, &custom) == SettingsResult::Ok &&
            password == config.default_ap_password && !custom);
    require(legacy.save_ap_password("another-password") == SettingsResult::Ok);
    require(legacy.load_ap_password(&password, &custom) == SettingsResult::Ok && custom && password == "another-password");
    Memory cached_only;
    StorageFaultLatch compatibility_latch;
    PersistentSettings compatibility(cached_only, compatibility_latch, config, DurabilityPolicy::LegacyReadback);
    cached_only.fail_at = 2;
    cached_only.visible_on_failure = true;
    require(compatibility.save_wifi(old) == SettingsResult::Ok);
    cached_only.reboot();
    WifiCredentials after_reboot;
    require(compatibility.load_wifi(&after_reboot) == SettingsResult::NotFound);
}
