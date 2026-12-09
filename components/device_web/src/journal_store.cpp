#include "device_web/journal_store.hpp"
#include "event_journal/codec.hpp"
#include <algorithm>

namespace device_web {
JournalResult JournalStorePort::read(JournalCursor after, size_t limit, JournalPage* page)
{
    return read_page(after, limit, page, false);
}
JournalResult JournalStorePort::read_before(JournalCursor before, size_t limit, JournalPage* page)
{
    return read_page(before, limit, page, true);
}
JournalResult JournalStorePort::read_page(JournalCursor cursor, size_t limit, JournalPage* page, bool reverse)
{
    if (!page || !store_.ready()) return JournalResult::Unavailable;
    page->events.clear();
    event_journal::Cursor next;
    bool has_more = false;
    const auto sink = [](const event_journal::Record& raw, void* context) {
        const auto event = event_journal::decode_event(raw);
        JournalRecord record;
        record.cursor = {event.id.epoch, event.id.sequence};
        if (event.elapsed_ms != event_journal::kUnknownElapsedMs) record.elapsed_ms = event.elapsed_ms;
        record.timestamp_ms = event.timestamp_ms;
        record.event_code = event.event_code;
        record.reason_code = event.reason_code;
        record.result = event.result;
        record.source = event.source;
        if (event.ota) {
            record.ota_attempt_id = event.ota->attempt_id;
            record.ota_image_size = event.ota->image_size;
        }
        record.slot = event.slot;
        record.subject.assign(event.name.begin(), std::find(event.name.begin(), event.name.end(), '\0'));
        static_cast<JournalPage*>(context)->events.push_back(std::move(record));
    };
    const auto reserve = [](size_t count, void* context) { static_cast<JournalPage*>(context)->events.reserve(count); };
    const auto result = reverse ? store_.visit_before({cursor.epoch, cursor.sequence}, limit, sink, reserve, page, &next, &has_more) :
                                 store_.visit_after({cursor.epoch, cursor.sequence}, limit, sink, reserve, page, &next, &has_more);
    if (result == event_journal::Result::Invalid)
        return store_.ready() ? JournalResult::InvalidCursor : JournalResult::Unavailable;
    if (result != event_journal::Result::Ok) return JournalResult::Unavailable;
    page->next = {next.epoch, next.sequence};
    page->has_more = has_more;
    return JournalResult::Ok;
}
}
