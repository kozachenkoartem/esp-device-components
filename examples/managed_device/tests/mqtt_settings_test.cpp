#include "mqtt_settings.hpp"

#include <cassert>
#include <string>

using managed_example::MqttSettings;
using managed_example::decode_mqtt_settings;
using managed_example::encode_mqtt_settings;
using managed_example::valid_mqtt_settings;

int main()
{
    MqttSettings source{true, "broker.local", 1883, "user", "secret", "home/gas"};
    const auto encoded = encode_mqtt_settings(source);
    MqttSettings restored;
    assert(!encoded.empty() && decode_mqtt_settings(encoded, &restored));
    assert(restored.enabled && restored.host == source.host && restored.port == source.port &&
           restored.username == source.username && restored.password == source.password &&
           restored.topic_prefix == source.topic_prefix);
    for (size_t size = 0; size < encoded.size(); ++size) {
        const std::vector<uint8_t> truncated(encoded.begin(), encoded.begin() + size);
        assert(!decode_mqtt_settings(truncated, &restored));
    }
    auto invalid = encoded;
    invalid.push_back(0);
    assert(!decode_mqtt_settings(invalid, &restored));
    invalid = encoded;
    invalid[0] = 2;
    assert(!decode_mqtt_settings(invalid, &restored));
    source.topic_prefix = "home/#";
    assert(!valid_mqtt_settings(source) && encode_mqtt_settings(source).empty());
    source.topic_prefix = "home/gas";
    source.host = "";
    assert(!valid_mqtt_settings(source));
    source.enabled = false;
    assert(valid_mqtt_settings(source));
    source.password = std::string(129, 'x');
    assert(!valid_mqtt_settings(source));
    source.password = "\xf0\x80\x80\x80";
    assert(!valid_mqtt_settings(source));
    source.password.clear();
    source.host = std::string(253, 'a');
    assert(valid_mqtt_settings(source));
    assert(decode_mqtt_settings(encode_mqtt_settings(source), &restored) && restored.host == source.host);
    source.host.push_back('a');
    assert(!valid_mqtt_settings(source));
}
