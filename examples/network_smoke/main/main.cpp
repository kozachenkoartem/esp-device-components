#include "device_network/owner.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {
constexpr char kHostname[] = "device-example";
constexpr char kApSsid[] = "Device-Setup";
constexpr TickType_t kPollDelay = pdMS_TO_TICKS(10);

class Settings final : public device_network::NetworkSettings {
public:
    device_network::SettingsResult load_wifi(device_network::WifiCredentials*) override
    { return device_network::SettingsResult::NotFound; }
    device_network::SettingsResult save_wifi(const device_network::WifiCredentials&) override
    { return device_network::SettingsResult::Failed; }
    device_network::SettingsResult load_ap_password(std::string* password, bool* custom) override
    { *password = CONFIG_DEVICE_NETWORK_EXAMPLE_AP_PASSWORD; *custom = true; return device_network::SettingsResult::Ok; }
    device_network::SettingsResult save_ap_password(const std::string&) override
    { return device_network::SettingsResult::Failed; }
};
}

extern "C" void app_main()
{
    static Settings settings;
    static device_network::NetworkOwner owner(settings);
    if (nvs_flash_init() != ESP_OK) return;
    if (owner.start({kHostname, kApSsid}) != ESP_OK) return;
    for (;;) { owner.poll(); vTaskDelay(kPollDelay); }
}
