#include "event_journal/codec.hpp"
#include <cstring>

namespace event_journal {
namespace {
constexpr uint32_t kTimestampMagic = 0x46544754;
constexpr uint32_t kOtaMagic = 0x41544f46;
constexpr uint32_t kEventMagic = 0x56454746;
constexpr uint16_t kExtensionVersion = 1;
constexpr uint16_t kEventSize = 4;
constexpr size_t kTimestampOffset = 160;
constexpr size_t kOtaOffset = 176;
constexpr size_t kEventOffset = 228;

template <typename T> void put(uint8_t* bytes, size_t offset, T value)
{
    for (size_t index = 0; index < sizeof(T); ++index) bytes[offset + index] = static_cast<uint8_t>(value >> (index * 8U));
}
template <typename T> T get(const uint8_t* bytes, size_t offset)
{
    T value = 0;
    for (size_t index = 0; index < sizeof(T); ++index) value |= static_cast<T>(bytes[offset + index]) << (index * 8U);
    return value;
}
}

Record encode_event(const Event& event)
{
    Record raw;
    raw.bytes.fill(0xff);
    auto* bytes = raw.bytes.data();
    bytes[6] = event.type; bytes[7] = event.result; bytes[8] = event.source;
    put<uint16_t>(bytes, 10, event.slot);
    put<uint64_t>(bytes, 24, event.elapsed_ms);
    std::memcpy(bytes + 32, event.name.data(), event.name.size());
    std::memcpy(bytes + 96, event.request_id.data(), event.request_id.size());
    if (event.timestamp_ms) {
        put<uint32_t>(bytes, kTimestampOffset, kTimestampMagic);
        put<uint16_t>(bytes, kTimestampOffset + 4, kExtensionVersion);
        bytes[kTimestampOffset + 6] = 1;
        put<uint64_t>(bytes, kTimestampOffset + 8, static_cast<uint64_t>(*event.timestamp_ms));
    }
    if (event.ota) {
        put<uint32_t>(bytes, kOtaOffset, kOtaMagic);
        put<uint16_t>(bytes, kOtaOffset + 4, kExtensionVersion);
        bytes[kOtaOffset + 6] = event.ota->digest_valid ? 1 : 0;
        put<uint64_t>(bytes, kOtaOffset + 8, event.ota->attempt_id);
        put<uint32_t>(bytes, kOtaOffset + 16, event.ota->image_size);
        std::memcpy(bytes + kOtaOffset + 20, event.ota->sha256.data(), event.ota->sha256.size());
    }
    if (event.event_code) {
        put<uint32_t>(bytes, kEventOffset, kEventMagic);
        put<uint16_t>(bytes, kEventOffset + 4, kExtensionVersion);
        put<uint16_t>(bytes, kEventOffset + 6, kEventSize);
        put<uint16_t>(bytes, kEventOffset + 8, event.event_code);
        put<uint16_t>(bytes, kEventOffset + 10, event.reason_code);
    }
    return raw;
}

Event decode_event(const Record& raw)
{
    const auto* bytes = raw.bytes.data();
    Event event;
    event.id = raw.id;
    event.type = bytes[6]; event.result = bytes[7]; event.source = bytes[8];
    event.slot = get<uint16_t>(bytes, 10);
    event.elapsed_ms = get<uint64_t>(bytes, 24);
    if (get<uint32_t>(bytes, kTimestampOffset) == kTimestampMagic &&
        get<uint16_t>(bytes, kTimestampOffset + 4) == kExtensionVersion && bytes[kTimestampOffset + 6] == 1)
        event.timestamp_ms = static_cast<int64_t>(get<uint64_t>(bytes, kTimestampOffset + 8));
    if (get<uint32_t>(bytes, kOtaOffset) == kOtaMagic && get<uint16_t>(bytes, kOtaOffset + 4) == kExtensionVersion) {
        OtaDetails details;
        details.attempt_id = get<uint64_t>(bytes, kOtaOffset + 8);
        details.image_size = get<uint32_t>(bytes, kOtaOffset + 16);
        details.digest_valid = bytes[kOtaOffset + 6] == 1;
        std::memcpy(details.sha256.data(), bytes + kOtaOffset + 20, details.sha256.size());
        if (details.attempt_id && details.image_size) event.ota = details;
    }
    if (get<uint32_t>(bytes, kEventOffset) == kEventMagic &&
        get<uint16_t>(bytes, kEventOffset + 4) == kExtensionVersion && get<uint16_t>(bytes, kEventOffset + 6) == kEventSize) {
        event.event_code = get<uint16_t>(bytes, kEventOffset + 8);
        event.reason_code = get<uint16_t>(bytes, kEventOffset + 10);
    }
    std::memcpy(event.name.data(), bytes + 32, event.name.size());
    std::memcpy(event.request_id.data(), bytes + 96, event.request_id.size());
    return event;
}
}
