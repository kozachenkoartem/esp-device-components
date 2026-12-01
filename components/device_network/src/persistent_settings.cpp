#include "device_network/persistent_settings.hpp"

namespace device_network {
namespace {
constexpr uint8_t kVersion = 1;

SettingsResult convert(device_storage::Result result)
{
    switch (result) {
    case device_storage::Result::Ok: return SettingsResult::Ok;
    case device_storage::Result::NotFound: return SettingsResult::NotFound;
    case device_storage::Result::Corrupt: return SettingsResult::Corrupt;
    case device_storage::Result::Failed: return SettingsResult::Failed;
    }
    return SettingsResult::Failed;
}

std::vector<uint8_t> encode_wifi(const WifiCredentials& credentials)
{
    std::vector<uint8_t> bytes{static_cast<uint8_t>(credentials.ssid.size()), static_cast<uint8_t>(credentials.password.size())};
    bytes.insert(bytes.end(), credentials.ssid.begin(), credentials.ssid.end());
    bytes.insert(bytes.end(), credentials.password.begin(), credentials.password.end());
    return bytes;
}

SettingsResult decode_wifi(const std::vector<uint8_t>& bytes, WifiCredentials* credentials)
{
    if (bytes.size() < 2 || bytes.size() != static_cast<size_t>(bytes[0]) + bytes[1] + 2) return SettingsResult::Corrupt;
    WifiCredentials decoded{std::string(bytes.begin() + 2, bytes.begin() + 2 + bytes[0]),
                            std::string(bytes.begin() + 2 + bytes[0], bytes.end())};
    if (!valid_wifi_credentials(decoded)) return SettingsResult::Corrupt;
    *credentials = std::move(decoded);
    return SettingsResult::Ok;
}
}

bool PersistentSettings::put(const std::string& key, const std::vector<uint8_t>& bytes)
{
    if (storage_.put(key, bytes) == device_storage::Result::Ok) return true;
    if (policy_ == DurabilityPolicy::LegacyReadback) {
        std::vector<uint8_t> observed;
        return storage_.get(key, &observed) == device_storage::Result::Ok && observed == bytes;
    }
    latch_.fail();
    return false;
}

bool PersistentSettings::erase(const std::string& key)
{
    const auto result = storage_.erase(key);
    if (result == device_storage::Result::Ok || result == device_storage::Result::NotFound) return true;
    if (policy_ == DurabilityPolicy::LegacyReadback) {
        std::vector<uint8_t> observed;
        return storage_.get(key, &observed) == device_storage::Result::NotFound;
    }
    latch_.fail();
    return false;
}

SettingsResult PersistentSettings::save_wifi(const WifiCredentials& credentials)
{
    if (unavailable()) return SettingsResult::Failed;
    if (!valid_wifi_credentials(credentials)) return SettingsResult::Corrupt;
    WifiCredentials old;
    const auto loaded = load_wifi(&old);
    if (loaded != SettingsResult::Ok && loaded != SettingsResult::NotFound) return loaded;
    std::vector<uint8_t> guard{kVersion, static_cast<uint8_t>(loaded == SettingsResult::Ok)};
    if (loaded == SettingsResult::Ok) {
        const auto previous = encode_wifi(old);
        guard.insert(guard.end(), previous.begin(), previous.end());
    }
    if (!put(config_.rollback_key, guard) || !put(config_.wifi_key, encode_wifi(credentials))) return SettingsResult::Failed;
    if (!erase(config_.rollback_key)) {
        if (policy_ == DurabilityPolicy::LegacyReadback) put(config_.rollback_key, guard);
        return SettingsResult::Failed;
    }
    return SettingsResult::Ok;
}

SettingsResult PersistentSettings::load_wifi(WifiCredentials* credentials)
{
    if (unavailable()) return SettingsResult::Failed;
    if (!credentials) return SettingsResult::Corrupt;
    std::vector<uint8_t> guard;
    const auto guard_result = storage_.get(config_.rollback_key, &guard);
    if (guard_result == device_storage::Result::Ok) {
        if (guard.size() < 2 || guard[0] != kVersion || guard[1] > 1) return SettingsResult::Corrupt;
        WifiCredentials old;
        if (guard[1]) {
            const std::vector<uint8_t> previous(guard.begin() + 2, guard.end());
            if (decode_wifi(previous, &old) != SettingsResult::Ok) return SettingsResult::Corrupt;
            if (!put(config_.wifi_key, previous)) return SettingsResult::Failed;
        } else {
            if (guard.size() != 2) return SettingsResult::Corrupt;
            if (!erase(config_.wifi_key)) return SettingsResult::Failed;
        }
        if (!erase(config_.rollback_key)) return SettingsResult::Failed;
        *credentials = std::move(old);
        return guard[1] ? SettingsResult::Ok : SettingsResult::NotFound;
    }
    if (guard_result != device_storage::Result::NotFound) return convert(guard_result);
    std::vector<uint8_t> bytes;
    const auto result = storage_.get(config_.wifi_key, &bytes);
    return result == device_storage::Result::Ok ? decode_wifi(bytes, credentials) : convert(result);
}

SettingsResult PersistentSettings::save_ap_password(const std::string& password)
{
    if (unavailable()) return SettingsResult::Failed;
    if (!valid_ap_password(password)) return SettingsResult::Corrupt;
    std::vector<uint8_t> bytes{kVersion};
    bytes.insert(bytes.end(), password.begin(), password.end());
    return put(config_.ap_password_key, bytes) ? SettingsResult::Ok : SettingsResult::Failed;
}

SettingsResult PersistentSettings::load_ap_password(std::string* password, bool* custom)
{
    if (unavailable()) return SettingsResult::Failed;
    if (!password || !custom) return SettingsResult::Corrupt;
    std::vector<uint8_t> bytes;
    const auto result = storage_.get(config_.ap_password_key, &bytes);
    if (result == device_storage::Result::NotFound) {
        *password = config_.default_ap_password;
        *custom = false;
        return SettingsResult::Ok;
    }
    if (result != device_storage::Result::Ok) return convert(result);
    if (bytes.empty() || bytes[0] != kVersion) return SettingsResult::Corrupt;
    std::string loaded(bytes.begin() + 1, bytes.end());
    if (!valid_ap_password(loaded)) return SettingsResult::Corrupt;
    *password = std::move(loaded);
    *custom = true;
    return SettingsResult::Ok;
}
}
