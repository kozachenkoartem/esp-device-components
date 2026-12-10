#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace managed_example {
struct MqttSettings {
    bool enabled = false;
    std::string host;
    uint16_t port = 1883;
    std::string username;
    std::string password;
    std::string topic_prefix = "home/device";
};

bool valid_mqtt_settings(const MqttSettings& value);
std::vector<uint8_t> encode_mqtt_settings(const MqttSettings& value);
bool decode_mqtt_settings(const std::vector<uint8_t>& bytes, MqttSettings* value);
}
