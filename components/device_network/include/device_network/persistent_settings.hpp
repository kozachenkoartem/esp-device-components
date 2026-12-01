#pragma once

#include "device_network/settings.hpp"
#include "device_storage/kv.hpp"
#include <atomic>
#include <utility>

namespace device_network {
enum class DurabilityPolicy { RebootRequired, LegacyReadback };

class StorageFaultLatch {
public:
    bool failed() const { return failed_.load(); }
    void fail() { failed_.store(true); }
private:
    std::atomic<bool> failed_{false};
};

struct PersistentSettingsConfig {
    std::string wifi_key;
    std::string rollback_key;
    std::string ap_password_key;
    std::string default_ap_password;
};

class PersistentSettings final : public NetworkSettings {
public:
    PersistentSettings(device_storage::KeyValueStore& storage, StorageFaultLatch& latch,
                       PersistentSettingsConfig config, DurabilityPolicy policy = DurabilityPolicy::RebootRequired)
        : storage_(storage), latch_(latch), config_(std::move(config)), policy_(policy) {}
    SettingsResult load_wifi(WifiCredentials* credentials) override;
    SettingsResult save_wifi(const WifiCredentials& credentials) override;
    SettingsResult load_ap_password(std::string* password, bool* custom) override;
    SettingsResult save_ap_password(const std::string& password) override;
private:
    bool unavailable() const { return policy_ == DurabilityPolicy::RebootRequired && latch_.failed(); }
    bool put(const std::string& key, const std::vector<uint8_t>& bytes);
    bool erase(const std::string& key);
    device_storage::KeyValueStore& storage_;
    StorageFaultLatch& latch_;
    PersistentSettingsConfig config_;
    DurabilityPolicy policy_;
};
}
