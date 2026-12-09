#include "device_web/journal.hpp"
#include "device_web/json.hpp"
#include "event_journal/events.hpp"
#include <algorithm>
#include <charconv>

namespace device_web {
namespace {
constexpr size_t kMaxSubjectBytes = 128;
constexpr size_t kJournalPageLimit = 32;
bool journal_cursor(const std::string& uri, JournalCursor* cursor, bool* reverse)
{
    const auto query = uri.find('?');
    if (query == std::string::npos) return true;
    constexpr char after[] = "?after=";
    constexpr char before[] = "?before=";
    *reverse = uri.compare(query, sizeof(before) - 1, before) == 0;
    if (!*reverse && uri.compare(query, sizeof(after) - 1, after) != 0) return false;
    const auto begin = uri.data() + query + (*reverse ? sizeof(before) - 1 : sizeof(after) - 1);
    const auto end = uri.data() + uri.size();
    const auto colon = std::find(begin, end, ':');
    if (begin == colon || colon == end || colon + 1 == end) return false;
    const auto epoch = std::from_chars(begin, colon, cursor->epoch);
    const auto sequence = std::from_chars(colon + 1, end, cursor->sequence);
    return epoch.ec == std::errc{} && epoch.ptr == colon && sequence.ec == std::errc{} && sequence.ptr == end &&
           ((cursor->epoch == 0 && cursor->sequence == 0) || (cursor->epoch != 0 && cursor->sequence != 0));
}
std::string cursor(const JournalCursor& value)
{
    return json_quote(std::to_string(value.epoch) + ":" + std::to_string(value.sequence));
}
}

std::string journal_json(const JournalPage& page, const std::vector<uint16_t>& subject_event_allowlist, bool reverse)
{
    std::string result = "{\"events\":[";
    bool comma = false;
    for (const auto& event : page.events) {
        if (comma) result += ',';
        comma = true;
        result += "{\"id\":" + cursor(event.cursor) + ",\"elapsed_ms\":" + (event.elapsed_ms ? json_quote(std::to_string(*event.elapsed_ms)) : "null") +
                  ",\"timestamp_ms\":" + (event.timestamp_ms ? std::to_string(*event.timestamp_ms) : "null") +
                  ",\"event_code\":" + std::to_string(event.event_code) + ",\"reason_code\":" + std::to_string(event.reason_code) +
                  ",\"result\":" + std::to_string(event.result) + ",\"source\":" + std::to_string(event.source);
        const bool allowed = std::find(subject_event_allowlist.begin(), subject_event_allowlist.end(), event.event_code) !=
                             subject_event_allowlist.end();
        if (allowed && event.slot) result += ",\"slot\":" + std::to_string(*event.slot);
        if (allowed && !event.subject.empty() && event.subject.size() <= kMaxSubjectBytes && valid_utf8(event.subject))
            result += ",\"subject\":" + json_quote(event.subject);
        const bool ota = event.event_code == static_cast<uint16_t>(event_journal::CommonEvent::OtaPrepared) ||
                         event.event_code == static_cast<uint16_t>(event_journal::CommonEvent::OtaConfirmed) ||
                         event.event_code == static_cast<uint16_t>(event_journal::CommonEvent::OtaFailed) ||
                         event.event_code == static_cast<uint16_t>(event_journal::CommonEvent::OtaRecoveryUnconfirmed);
        if (ota && event.ota_attempt_id && *event.ota_attempt_id && event.ota_image_size && *event.ota_image_size)
            result += ",\"ota_attempt_id\":" + json_quote(std::to_string(*event.ota_attempt_id)) +
                      ",\"ota_image_size\":" + std::to_string(*event.ota_image_size);
        result += '}';
    }
    return result + (reverse ? "],\"next_before\":" : "],\"next_after\":") + cursor(page.next) + ",\"has_more\":" + (page.has_more ? "true}" : "false}");
}

JournalResponse journal_response(const std::string& uri, JournalPort* journal,
                                 const std::vector<uint16_t>& subject_event_allowlist)
{
    JournalCursor after;
    bool reverse = false;
    if (!journal_cursor(uri, &after, &reverse)) return {400, "{\"error\":\"Invalid cursor\"}"};
    if (!journal) return {503, "{\"error\":\"Journal unavailable\"}"};
    JournalPage page;
    const auto result = reverse ? journal->read_before(after, kJournalPageLimit, &page) : journal->read(after, kJournalPageLimit, &page);
    if (result == JournalResult::InvalidCursor) return {409, "{\"error\":\"Journal cursor requires reset\"}"};
    if (result != JournalResult::Ok || page.events.size() > kJournalPageLimit)
        return {503, "{\"error\":\"Journal unavailable\"}"};
    return {200, journal_json(page, subject_event_allowlist, reverse)};
}
}
