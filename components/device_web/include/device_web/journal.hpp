#pragma once

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace device_web {
struct JournalCursor {
    uint32_t epoch = 0;
    uint64_t sequence = 0;
};

struct JournalRecord {
    JournalCursor cursor;
    std::optional<uint64_t> elapsed_ms;
    std::optional<int64_t> timestamp_ms;
    uint16_t event_code = 0;
    uint16_t reason_code = 0;
    uint8_t result = 0;
    uint8_t source = 0;
    std::optional<uint16_t> slot;
    std::optional<uint64_t> ota_attempt_id;
    std::optional<uint32_t> ota_image_size;
    std::string subject;
};

struct JournalPage {
    std::vector<JournalRecord> events;
    JournalCursor next;
    bool has_more = false;
};

enum class JournalResult { Ok, InvalidCursor, Unavailable };
class JournalPort {
public:
    virtual ~JournalPort() = default;
    virtual JournalResult read(JournalCursor after, size_t limit, JournalPage* page) = 0;
    virtual JournalResult read_before(JournalCursor, size_t, JournalPage*) { return JournalResult::Unavailable; }
};

std::string journal_json(const JournalPage& page, const std::vector<uint16_t>& subject_event_allowlist, bool reverse = false);
struct JournalResponse {
    int status;
    std::string body;
};
JournalResponse journal_response(const std::string& uri, JournalPort* journal,
                                 const std::vector<uint16_t>& subject_event_allowlist);
}
