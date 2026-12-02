#include "event_journal/codec.hpp"
#include <cstdlib>

namespace {
void require(bool value) { if (!value) std::abort(); }
}

int main()
{
    using namespace event_journal;
    MemoryStorage storage;
    Store store(storage);
    require(store.initialize() == Result::Ok);
    Event event;
    event.type = 6; event.result = 2; event.source = 1; event.slot = 7; event.elapsed_ms = 42;
    event.timestamp_ms = 1700000000123;
    event.ota = OtaDetails{123, 4096, {}, true};
    event.event_code = 0x0201; event.reason_code = 4;
    auto encoded = encode_event(event);
    require(store.append(&encoded) == Result::Ok);
    Page page;
    require(store.read_after({}, 1, &page) == Result::Ok && page.events.size() == 1);
    const auto decoded = decode_event(page.events.front());
    require(decoded.id.epoch == 1 && decoded.id.sequence == 1 && decoded.type == 6 && decoded.result == 2 &&
            decoded.source == 1 && decoded.slot == 7 && decoded.elapsed_ms == 42 && decoded.timestamp_ms &&
            *decoded.timestamp_ms == 1700000000123 && decoded.ota && decoded.ota->attempt_id == 123 &&
            decoded.ota->image_size == 4096 && decoded.event_code == 0x0201 && decoded.reason_code == 4);
    require(page.events.front().bytes[160] == 0x54 && page.events.front().bytes[176] == 0x46 &&
            page.events.front().bytes[228] == 0x46);
    auto unknown = page.events.front();
    unknown.bytes[232] = 2;
    require(decode_event(unknown).event_code == 0);
}
