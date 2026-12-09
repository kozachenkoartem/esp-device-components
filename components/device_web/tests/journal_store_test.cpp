#include "device_web/journal_store.hpp"
#include "event_journal/codec.hpp"
#include <cstdlib>

namespace {
void require(bool value) { if (!value) std::abort(); }
}

int main()
{
    event_journal::MemoryStorage storage;
    event_journal::Store store(storage);
    device_web::JournalStorePort port(store);
    device_web::JournalPage page;
    require(port.read({}, 32, &page) == device_web::JournalResult::Unavailable);
    require(store.initialize() == event_journal::Result::Ok);
    event_journal::Event event;
    event.event_code = 0x0104;
    event.reason_code = 9;
    event.elapsed_ms = 42;
    auto encoded = event_journal::encode_event(event);
    require(store.append(&encoded) == event_journal::Result::Ok);
    require(port.read({}, 32, &page) == device_web::JournalResult::Ok && page.events.size() == 1);
    require(page.events[0].event_code == 0x0104 && page.events[0].reason_code == 9 &&
            page.events[0].elapsed_ms == 42 && page.next.epoch == 1 && page.next.sequence == 1);
    require(port.read({9, 1}, 32, &page) == device_web::JournalResult::InvalidCursor);
    auto later = event_journal::encode_event(event);
    require(store.append(&later) == event_journal::Result::Ok);
    const auto response = device_web::journal_response("/api/device/events?before=0:0", &port, {});
    require(response.status == 200 && response.body.find("\"next_before\":\"1:1\"") != std::string::npos &&
            response.body.find("1:2") < response.body.find("1:1"));
}
