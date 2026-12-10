#include "mqtt_settings.hpp"

#include <utility>

namespace managed_example {
namespace {
constexpr uint8_t kVersion = 1;
constexpr size_t kMaxFieldBytes = 128;
constexpr size_t kMaxHostBytes = 253;

bool valid_utf8(const std::string& value)
{
    for (size_t i = 0; i < value.size();) {
        const auto c = static_cast<unsigned char>(value[i]);
        if (c < 0x80) {
            if (c == 0) return false;
            ++i;
            continue;
        }
        const size_t width = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 :
                             c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        if (!width || i + width > value.size()) return false;
        for (size_t j = 1; j < width; ++j)
            if ((static_cast<unsigned char>(value[i + j]) & 0xc0) != 0x80) return false;
        const auto next = static_cast<unsigned char>(value[i + 1]);
        if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
            (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90)) return false;
        i += width;
    }
    return true;
}
}

bool valid_mqtt_settings(const MqttSettings& value)
{
    const auto text_valid = [](const std::string& text, size_t max_size) {
        return text.size() <= max_size && valid_utf8(text);
    };
    if (!value.port || !text_valid(value.host, kMaxHostBytes) || !text_valid(value.username, kMaxFieldBytes) ||
        !text_valid(value.password, kMaxFieldBytes) || !text_valid(value.topic_prefix, kMaxFieldBytes) || value.topic_prefix.empty() ||
        value.topic_prefix.front() == '/' || value.topic_prefix.back() == '/') return false;
    if (value.enabled && value.host.empty()) return false;
    for (const unsigned char c : value.host)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':')) return false;
    for (const unsigned char c : value.topic_prefix)
        if (c < 0x20 || c == '+' || c == '#' || c == '\\') return false;
    return true;
}

std::vector<uint8_t> encode_mqtt_settings(const MqttSettings& value)
{
    if (!valid_mqtt_settings(value)) return {};
    std::vector<uint8_t> bytes{kVersion, static_cast<uint8_t>(value.enabled),
                               static_cast<uint8_t>(value.port), static_cast<uint8_t>(value.port >> 8)};
    for (const auto* field : {&value.host, &value.username, &value.password, &value.topic_prefix}) {
        bytes.push_back(static_cast<uint8_t>(field->size()));
        bytes.insert(bytes.end(), field->begin(), field->end());
    }
    return bytes;
}

bool decode_mqtt_settings(const std::vector<uint8_t>& bytes, MqttSettings* value)
{
    if (!value || bytes.size() < 4 || bytes[0] != kVersion || bytes[1] > 1) return false;
    MqttSettings decoded;
    decoded.enabled = bytes[1] != 0;
    decoded.port = static_cast<uint16_t>(bytes[2] | (static_cast<uint16_t>(bytes[3]) << 8));
    size_t pos = 4;
    for (auto* field : {&decoded.host, &decoded.username, &decoded.password, &decoded.topic_prefix}) {
        if (pos >= bytes.size()) return false;
        const size_t size = bytes[pos++];
        if (size > bytes.size() - pos) return false;
        field->assign(bytes.begin() + pos, bytes.begin() + pos + size);
        pos += size;
    }
    if (pos != bytes.size() || !valid_mqtt_settings(decoded)) return false;
    *value = std::move(decoded);
    return true;
}
}
