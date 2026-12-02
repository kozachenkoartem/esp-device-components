#pragma once

#include "event_journal/store.hpp"
#include <array>
#include <optional>
#include <limits>

namespace event_journal {
inline constexpr uint64_t kUnknownElapsedMs = std::numeric_limits<uint64_t>::max();
struct OtaDetails {
    uint64_t attempt_id = 0;
    uint32_t image_size = 0;
    std::array<uint8_t, 32> sha256{};
    bool digest_valid = true;
};

struct Event {
    Cursor id;
    uint8_t type = 0;
    uint8_t result = 0;
    uint8_t source = 0;
    uint16_t slot = 0;
    uint64_t elapsed_ms = 0;
    std::optional<int64_t> timestamp_ms;
    std::optional<OtaDetails> ota;
    std::array<char, 64> name{};
    std::array<char, 64> request_id{};
    uint16_t event_code = 0;
    uint16_t reason_code = 0;
};

Record encode_event(const Event& event);
Event decode_event(const Record& record);
}
