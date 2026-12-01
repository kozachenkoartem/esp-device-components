#pragma once

#include "mdns.h"
#include <cstdint>
#include <string>

namespace device_web {
inline esp_err_t announce_https(const std::string& hostname, const std::string& instance, uint16_t port)
{
    auto result = mdns_init();
    if (result == ESP_OK) result = mdns_hostname_set(hostname.c_str());
    if (result == ESP_OK) result = mdns_instance_name_set(instance.c_str());
    if (result == ESP_OK) result = mdns_service_add(nullptr, "_https", "_tcp", port, nullptr, 0);
    return result;
}
}
