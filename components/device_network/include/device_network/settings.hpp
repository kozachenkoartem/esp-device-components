#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace device_network {
enum class SettingsResult : uint8_t { Ok, NotFound, Corrupt, Failed };

struct WifiCredentials {
    std::string ssid;
    std::string password;
};

inline bool valid_wifi_credentials(const WifiCredentials& credentials)
{
    return !credentials.ssid.empty() && credentials.ssid.size() <= 32 && credentials.password.size() <= 63 &&
        credentials.ssid.find('\0') == std::string::npos && credentials.password.find('\0') == std::string::npos;
}

inline bool valid_ap_password(const std::string& password)
{
    return password.size() >= 8 && password.size() <= 63 &&
        std::all_of(password.begin(), password.end(), [](unsigned char c) { return c >= 0x20 && c <= 0x7e; });
}

// Методы вызываются владельцем сети и могут восстанавливать ранее прерванную запись.
class NetworkSettings {
public:
    virtual ~NetworkSettings() = default;
    virtual SettingsResult load_wifi(WifiCredentials* credentials) = 0;
    virtual SettingsResult save_wifi(const WifiCredentials& credentials) = 0;
    virtual SettingsResult load_ap_password(std::string* password, bool* custom) = 0;
    virtual SettingsResult save_ap_password(const std::string& password) = 0;
};
}
